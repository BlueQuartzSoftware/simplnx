/* ============================================================================
 * Copyright (c) 2020 BlueQuartz Software, LLC
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * Redistributions of source code must retain the above copyright notice, this
 * list of conditions and the following disclaimer.
 *
 * Redistributions in binary form must reproduce the above copyright notice, this
 * list of conditions and the following disclaimer in the documentation and/or
 * other materials provided with the distribution.
 *
 * Neither the names of any of the BlueQuartz Software contributors
 * may be used to endorse or promote products derived from this software without
 * specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 *
 * ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~ */
#pragma once

#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/Types.hpp"

#include <algorithm>
#include <fmt/ranges.h>
#include <nonstd/span.hpp>

#include <array>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/*' '(0x20)space(SPC)
 * '\t'(0x09)horizontal tab(TAB)
 * '\n'(0x0a)newline(LF)
 * '\v'(0x0b)vertical tab(VT)
 * '\f'(0x0c)feed(FF)
 * '\r'(0x0d)carriage return (CR)
 */

namespace nx::core::string_utilities
{
namespace detail
{
template <bool ProcessEmptyV, class InputIt, class ForwardIt, typename TokenT>
void Tokenize(InputIt first, InputIt last, ForwardIt s_first, ForwardIt s_last, std::vector<TokenT>& tokens)
{
  while(true)
  {
    const auto posPtr = std::find_first_of(first, last, s_first, s_last);
    if(first != posPtr)
    {
      tokens.emplace_back(std::string{first, posPtr});
    }
    else
    {
      if constexpr(ProcessEmptyV)
      {
        tokens.emplace_back("");
      }
    }
    if(posPtr == last)
    {
      break;
    }
    first = std::next(posPtr);
  }
}

template <bool ConsecutiveAsEmptyV, bool EmptyInitialV, bool EmptyFinalV>
struct SplitTypeOptions
{
  static constexpr bool k_AllowConsecutiveAsEmpty = ConsecutiveAsEmptyV;
  static constexpr bool k_AllowEmptyInital = EmptyInitialV;
  static constexpr bool k_AllowEmptyFinal = EmptyFinalV;
};

using SplitIgnoreEmptyType = SplitTypeOptions<false, false, false>;
using SplitAllowAllType = SplitTypeOptions<true, true, true>;
using SplitNoStripIgnoreConsecutiveType = SplitTypeOptions<false, true, true>;
using SplitOnlyConsecutiveType = SplitTypeOptions<true, false, false>;
using SplitAllowEmptyLeftAnalyzeType = SplitTypeOptions<true, true, false>;
using SplitAllowEmptyRightAnalyzeType = SplitTypeOptions<true, false, true>;

template <class SplitTypeOptionsV = SplitIgnoreEmptyType>
inline std::vector<std::string> OptimizedSplit(std::string_view str, nonstd::span<const char> delimiters)
{
  if(str.empty())
  {
    return {};
  }
  // NOLINTNEXTLINE(readability-qualified-auto) This is an iterator. It is a pointer only with some standard libraries.
  auto endPosPtr = str.end();
  // NOLINTNEXTLINE(readability-qualified-auto) This is an iterator. It is a pointer only with some standard libraries.
  auto startPosPtr = str.begin();

  std::vector<std::string> tokens;
  tokens.reserve(str.size() / 2);

  if constexpr(SplitTypeOptionsV::k_AllowEmptyInital)
  {
    if(std::ranges::find(delimiters, str[0]) != delimiters.end())
    {
      tokens.emplace_back("");
      startPosPtr++;
    }
  }

  if constexpr(!SplitTypeOptionsV::k_AllowEmptyFinal)
  {
    if(std::ranges::find(delimiters, str[str.size() - 1]) != delimiters.end())
    {
      endPosPtr--;
    }
  }

  if constexpr(!SplitTypeOptionsV::k_AllowConsecutiveAsEmpty)
  {
    Tokenize<false>(startPosPtr, endPosPtr, delimiters.begin(), delimiters.end(), tokens);
    if constexpr(SplitTypeOptionsV::k_AllowEmptyFinal)
    {
      if(std::ranges::find(delimiters, str[str.size() - 1]) != delimiters.end())
      {
        tokens.emplace_back("");
      }
    }
  }
  else
  {
    if constexpr(!SplitTypeOptionsV::k_AllowEmptyInital)
    {
      if(std::ranges::find(delimiters, str[0]) != delimiters.end())
      {
        startPosPtr++;
      }
    }
    Tokenize<true>(startPosPtr, endPosPtr, delimiters.begin(), delimiters.end(), tokens);
  }

  tokens.shrink_to_fit();

  // No Delimiters found
  if(tokens.empty())
  {
    tokens.emplace_back(str);
  }

  return tokens;
}
} // namespace detail

inline constexpr StringLiteralType k_Whitespaces = " \t\f\v\n\r";

/**
 * @brief Replace characters in a string. If 'from' is empty, the origin string is returned.
 * @param inputString Input String
 * @param from Characters to replace (These characters are being replaced)
 * @param to The characters to be used as the replacement
 * @return The modified string
 */
inline std::string Replace(std::string inputString, std::string_view from, std::string_view to)
{
  usize startPos = 0;
  if(from.empty())
  {
    return inputString;
  }
  while((startPos = inputString.find(from, startPos)) != std::string::npos)
  {
    inputString.replace(startPos, from.length(), to);
    startPos += to.length();
  }
  return inputString;
}

inline std::string Ltrim(std::string_view str)
{
  if(str.empty())
  {
    return "";
  }

  std::string::size_type front = str.find_first_not_of(k_Whitespaces);
  if(front == std::string::npos)
  {
    return "";
  }

  return std::string(str.substr(front));
}

inline std::string Rtrim(std::string_view str)
{
  if(str.empty())
  {
    return "";
  }

  std::string::size_type back = str.find_last_not_of(k_Whitespaces);
  if(back == std::string::npos)
  {
    return "";
  }

  return std::string(str.substr(0, back + 1));
}

inline std::string Trimmed(std::string_view str)
{
  if(str.empty())
  {
    return "";
  }

  std::string::size_type back = str.find_last_not_of(k_Whitespaces);
  if(back == std::string::npos)
  {
    return "";
  }

  std::string::size_type front = str.find_first_not_of(k_Whitespaces);

  return std::string(str.substr(front, back - front + 1));
}

/**
 * @brief
 *
 * @param value input string to check
 * @param startingStr The starting string to check the input string for.
 * @return True or False if the given string starts with the given startingStr
 */
inline bool StartsWith(std::string_view value, std::string_view startingStr)
{
  if(startingStr.size() > value.size())
  {
    return false;
  }
  return std::equal(startingStr.begin(), startingStr.end(), value.begin());
}

/**
 * @brief
 *
 * @param value input string to check
 * @param ending The ending to check the input string for.
 * @return True or False if the given string ends with the given ending
 */
inline bool EndsWith(std::string_view value, std::string_view ending)
{
  if(ending.size() > value.size())
  {
    return false;
  }
  return std::equal(ending.rbegin(), ending.rend(), value.rbegin());
}

enum SplitType : uint8
{
  IgnoreEmpty,
  AllowAll,
  NoStripIgnoreConsecutive,
  OnlyConsecutive,
  AllowEmptyLeftAnalyze,
  AllowEmptyRightAnalyze
};

inline std::vector<std::string> SpecificSplit(std::string_view str, nonstd::span<const char> delimiters, SplitType splitType)
{
  switch(splitType)
  {
  case IgnoreEmpty:
    return detail::OptimizedSplit<detail::SplitIgnoreEmptyType>(str, delimiters);
  case AllowAll:
    return detail::OptimizedSplit<detail::SplitAllowAllType>(str, delimiters);
  case NoStripIgnoreConsecutive:
    return detail::OptimizedSplit<detail::SplitNoStripIgnoreConsecutiveType>(str, delimiters);
  case OnlyConsecutive:
    return detail::OptimizedSplit<detail::SplitOnlyConsecutiveType>(str, delimiters);
  case AllowEmptyLeftAnalyze:
    return detail::OptimizedSplit<detail::SplitAllowEmptyLeftAnalyzeType>(str, delimiters);
  case AllowEmptyRightAnalyze:
    return detail::OptimizedSplit<detail::SplitAllowEmptyRightAnalyzeType>(str, delimiters);
  }

  return {};
}

inline std::vector<std::string> Split(std::string_view str, nonstd::span<const char> delimiters, bool keepEmptyTokens)
{
  if(keepEmptyTokens)
  {
    // Split Allow All was selected to match QString's base split functionality
    return detail::OptimizedSplit<detail::SplitAllowAllType>(str, delimiters);
  }

  return detail::OptimizedSplit<detail::SplitIgnoreEmptyType>(str, delimiters);
}

inline std::vector<std::string> Split(std::string_view str, char delim)
{
  std::array<char, 1> delimiters = {delim};
  return detail::OptimizedSplit<detail::SplitIgnoreEmptyType>(str, delimiters);
}

inline std::string Join(nonstd::span<std::string_view> vec, std::string_view delim)
{
  return fmt::format("{}", fmt::join(vec, delim));
}

inline bool Contains(std::string_view str, std::string_view val)
{
  return str.find(val) != std::string::npos;
}

inline bool Contains(std::string_view str, char val)
{
  return str.find(val) != std::string::npos;
}

inline std::string Chop(std::string_view str, usize numElements)
{
  return std::string(str.substr(0, str.size() - numElements));
}
inline std::string Chop(std::string_view str, std::string_view chopFrom)
{
  if(str.empty())
  {
    return "";
  }

  std::string::size_type back = str.find_last_not_of(chopFrom);
  if(back == std::string::npos)
  {
    return "";
  }

  return std::string(str.substr(0, back + 1));
}

inline std::string Chopr(std::string_view str, usize numElements)
{
  return std::string(str.substr(numElements, str.size() - numElements));
}

template <typename T>
inline std::string Number(T arg)
{
  std::stringstream ss;
  if constexpr(std::is_floating_point_v<T>)
  {
    ss.precision(std::numeric_limits<T>::digits10);
  }
  ss << arg;
  return ss.str();
}

inline std::string Simplified(std::string_view text)
{
  if(text.empty())
  {
    return "";
  }
  std::string out = Trimmed(text);
  std::string finalString;
  for(char c : out)
  {
    if(std::isspace(static_cast<unsigned char>(c)) == 0)
    {
      finalString += c;
    }
    else
    {
      finalString += ' ';
    }
  }
  return finalString;
}

/**
 * @brief Converts a char to its uppercase version according to the current locale.
 * Uses std::toupper internally.
 * @param c
 * @return char
 */
inline char ToUpper(char c)
{
  return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
}

/**
 * @brief Converts a char to its lowercase version according to the current locale.
 * Uses std::tolower internally.
 * @param c
 * @return char
 */
inline char ToLower(char c)
{
  return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

/**
 * @brief Converts the given string to uppercase.
 * Assumes that the string is ASCII.
 * @param input
 * @return std::string
 */
inline std::string ToUpper(std::string input)
{
  for(char& c : input)
  {
    c = ToUpper(c);
  }
  return input;
}

/**
 * @brief Converts the given string to lowercase.
 * Assumes that the string is ASCII.
 * @param input
 * @return std::string
 */
inline std::string ToLower(std::string input)
{
  for(char& c : input)
  {
    c = ToLower(c);
  }
  return input;
}

/**
 * @brief Calculates the Levenshtein distance between two strings.
 * @param s1
 * @param s2
 * @return uint32
 */
inline uint32 CalculateLevenshteinDistance(const std::string& s1, const std::string& s2)
{
  usize len1 = s1.size();
  usize len2 = s2.size();
  std::vector<std::vector<uint32>> d(len1 + 1, std::vector<uint32>(len2 + 1));

  d[0][0] = 0;
  for(uint32 i = 1; i <= len1; ++i)
  {
    d[i][0] = i;
  }
  for(uint32 i = 1; i <= len2; ++i)
  {
    d[0][i] = i;
  }

  for(uint32 i = 1; i <= len1; ++i)
  {
    for(uint32 j = 1; j <= len2; ++j)
    {
      d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (s1[i - 1] == s2[j - 1] ? 0 : 1)});
    }
  }
  return d[len1][len2];
}

using BestMatchType = std::tuple<std::string, std::string, uint32_t>;

/**
 * @brief Finds the best matches between two lists of strings using the Levenshtein distance.
 * @param vec1
 * @param vec2
 * @return std::vector<std::pair<std::string, std::string>>
 */
inline std::vector<BestMatchType> FindBestMatches(const std::vector<std::string>& vec1, const std::vector<std::string>& vec2)
{

  std::vector<BestMatchType> bestMatches;
  std::vector<std::pair<std::string, std::string>> bestPairs;
  for(const auto& word1 : vec1)
  {
    uint32 bestDistance = std::numeric_limits<uint32>::max();
    std::string bestMatch;
    for(const auto& word2 : vec2)
    {
      uint32 currentDistance = CalculateLevenshteinDistance(word1, word2);
      if(currentDistance < bestDistance)
      {
        bestDistance = currentDistance;
        bestMatch = word2;
      }
    }
    bestPairs.emplace_back(word1, bestMatch);
    bestMatches.emplace_back(word1, bestMatch, bestDistance);
  }
  // return bestPairs;
  return bestMatches;
}

/**
 * @brief Creates a '0' padded string from a number based on maxIndex which dictates how many zeros there will be.
 * @param index The index in the string
 * @param maxIndex The max Index which determines the number of padding digits.
 * @return String
 */
inline std::string GenerateIndexString(int32 index, int32 maxIndex)
{
  std::string numStr = fmt::format("{}", index);

  if(maxIndex >= 10)
  {
    int mag = 0;
    int max = maxIndex;
    while(max > 0)
    {
      mag++;
      max = max / 10;
    }
    std::stringstream ss; // Create a stringstream to set up the padding
    ss << std::setw(mag) << std::setfill('0') << index;
    numStr = ss.str();
  }
  return numStr;
}

/**
 * @brief Formats a dimension container with axis labels (e.g., "X=128, Y=256, Z=64").
 *
 * Labels are assigned based on dimensionality using the convention that X is always
 * the fastest-moving dimension:
 *   1D: X
 *   2D: Y, X (slowest to fastest)
 *   3D: Z, Y, X
 *   4D: T, Z, Y, X
 *   5D: M, T, Z, Y, X
 *   6D: N, M, T, Z, Y, X
 *   7D+: A, B, C, ... (alphabetical fallback)
 *
 * Values are displayed slowest-to-fastest by default. When reverseDims is true the
 * values are reversed before labeling, which is useful when converting an XYZ-ordered
 * container (like ImageGeom::getDimensions()) for comparison against ZYX-ordered data.
 *
 * @tparam ContainerT Any indexable container with operator[] and size() (SizeVec3, ShapeType, std::array, etc.)
 * @param dims The dimension values
 * @param reverseDims If true, reverse the values before applying labels
 * @return Formatted string, e.g., "Z=64, Y=256, X=128"
 */
template <typename ContainerT>
inline std::string FormatDimensions(const ContainerT& dims, bool reverseDims = false)
{
  constexpr std::string_view k_KnownLabels = "NMTZYX";
  const usize numDims = dims.size();

  if(numDims == 0)
  {
    return "";
  }

  // Build ordered values
  std::vector<usize> ordered(numDims);
  for(usize i = 0; i < numDims; i++)
  {
    ordered[i] = reverseDims ? dims[numDims - 1 - i] : dims[i];
  }

  // Build labels (slowest to fastest)
  std::vector<char> labels(numDims);
  if(numDims <= k_KnownLabels.size())
  {
    // Use known labels: for N dims, take the rightmost N characters of "NMTZYX"
    usize offset = k_KnownLabels.size() - numDims;
    for(usize i = 0; i < numDims; i++)
    {
      labels[i] = k_KnownLabels[offset + i];
    }
  }
  else
  {
    // Alphabetical fallback for > 6 dimensions
    for(usize i = 0; i < numDims; i++)
    {
      labels[i] = static_cast<char>('A' + i);
    }
  }

  std::string result;
  for(usize i = 0; i < numDims; i++)
  {
    if(i > 0)
    {
      result += ", ";
    }
    result += fmt::format("{}={}", labels[i], ordered[i]);
  }
  return result;
}

/**
 * @brief Formats a 3D geometry dimension container (e.g., from ImageGeom::getDimensions()).
 * Input is expected in XYZ order (fastest to slowest). Output displays as "Z=, Y=, X="
 * (slowest to fastest) by default, matching the standard dimension reporting convention.
 *
 * @tparam ContainerT Any indexable container with operator[] and size()
 * @param dims The dimension values in XYZ order
 * @param reverseDims If true, treats input as ZYX order instead
 * @return Formatted string, e.g., "Z=64, Y=256, X=128"
 */
template <typename ContainerT>
inline std::string FormatDimensions3D(const ContainerT& dims, bool reverseDims = false)
{
  if(dims.size() != 3)
  {
    return fmt::format("Expected 3 dimensions but got {}", dims.size());
  }
  // ImageGeom::getDimensions() returns XYZ — reverse to ZYX for slowest-to-fastest display
  return FormatDimensions(dims, !reverseDims);
}

/**
 * @brief Formats a 3D tuple shape container (e.g., from IDataArray::getTupleShape()).
 * Input is expected in ZYX order (slowest to fastest). Output displays as "Z=, Y=, X="
 * (slowest to fastest) by default, matching the storage order.
 *
 * @tparam ContainerT Any indexable container with operator[] and size()
 * @param shape The tuple shape values in ZYX order
 * @param reverseDims If true, reverses values before labeling (e.g., to display XYZ-first)
 * @return Formatted string, e.g., "Z=64, Y=256, X=128"
 */
template <typename ContainerT>
inline std::string FormatTupleShape3D(const ContainerT& shape, bool reverseDims = false)
{
  if(shape.size() != 3)
  {
    return fmt::format("Expected 3 dimensions but got {}", shape.size());
  }
  // getTupleShape() returns ZYX — already slowest-to-fastest, no reversal needed by default
  return FormatDimensions(shape, reverseDims);
}

} // namespace nx::core::string_utilities
