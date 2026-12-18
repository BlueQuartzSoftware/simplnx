#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Common/Types.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <tuple>

namespace fs = std::filesystem;

namespace nx::core
{
namespace stl_constants
{
inline constexpr size_t k_StlHeaderLength = 80;

/**
 * @brief The number of float32 values that make up a single binary STL triangle record:
 * 3 for the facet normal plus 3 each for the 3 vertices.
 */
inline constexpr size_t k_StlElementCount = 12;

/**
 * @brief The size, in bytes, of the fixed portion at the front of a binary STL file: the
 * 80 byte header followed by the uint32 triangle count. (80 + 4 = 84)
 */
inline constexpr uintmax_t k_StlFixedHeaderBytes = k_StlHeaderLength + sizeof(uint32_t);

/**
 * @brief The size, in bytes, of a single binary STL triangle record: 12 float32 values
 * followed by the uint16 "attribute byte count". (48 + 2 = 50)
 */
inline constexpr uintmax_t k_StlTriangleBytes = (k_StlElementCount * sizeof(float)) + sizeof(uint16_t);

inline constexpr int32_t k_InputFileNotSet = -1100;
inline constexpr int32_t k_InputFileDoesNotExist = -1101;
inline constexpr int32_t k_UnsupportedFileType = -1102;
inline constexpr int32_t k_ErrorOpeningFile = -1103;
inline constexpr int32_t k_StlHeaderParseError = -1104;
inline constexpr int32_t k_TriangleCountParseError = -1105;
inline constexpr int32_t k_TriangleParseError = -1106;
inline constexpr int32_t k_AttributeParseError = -1107;
inline constexpr int32_t k_StlFileLengthError = -1108;
inline constexpr int32 k_MeshSizeOverflow = -1109;
inline constexpr int32 k_HeaderSeekError = -1110;
inline constexpr int32 k_AttributeSeekError = -1111;
inline constexpr int32 k_FileSizeError = -1125;

enum class StlFileType : int
{
  Binary = 0,
  ASCI = 1,
  FileOpenError = 2,
  HeaderParseError = 3
};

/**
 * @brief The result of stl_utilities::SanityCheckFile().
 *
 * On failure, @c error and @c error_message describe the problem. All file metadata
 * retains its default values.
 */
struct SIMPLNXCORE_EXPORT StlFileCheck
{
  /** @brief Zero on success, otherwise one of the stl_constants error codes. */
  int32_t error = 0;
  /** @brief Human readable description of the failure. Empty on success. */
  std::string error_message;
  /** @brief The raw 80 byte file header. */
  std::string header;
  /** @brief The unsigned triangle count stored immediately after the 80-byte header. */
  uint32 num_triangles = 0;
  /** @brief The size of the file on disk, in bytes. */
  uintmax_t file_size = 0;
  /**
   * @brief True when the file actually carries per-triangle attribute payload bytes and the
   * reader should therefore honor each triangle's "attribute byte count" field. When false
   * the reader must ignore that field entirely.
   */
  bool attribute_payload_present = false;
};
} // namespace stl_constants

namespace stl_utilities
{
/**
 * @brief RAII guard that closes a C @c FILE* when it leaves scope.
 */
class SIMPLNXCORE_EXPORT StlFileSentinel
{
public:
  explicit StlFileSentinel(FILE* file)
  : m_File(file)
  {
  }
  ~StlFileSentinel() noexcept
  {
    if(m_File != nullptr)
    {
      std::ignore = std::fclose(m_File);
    }
  }
  StlFileSentinel(const StlFileSentinel&) = delete;            // Copy Constructor Not Implemented
  StlFileSentinel(StlFileSentinel&&) = delete;                 // Move Constructor Not Implemented
  StlFileSentinel& operator=(const StlFileSentinel&) = delete; // Copy Assignment Not Implemented
  StlFileSentinel& operator=(StlFileSentinel&&) = delete;      // Move Assignment Not Implemented

private:
  FILE* m_File = nullptr;
};

// -----------------------------------------------------------------------------
/**
 * @brief This function will determine if the given STL file is ASCII or BINARY.
 *
 * This could give a false positive for BINARY for _any_ file that doesn't have
 * the first few lines of a valid ASCII STL file.
 * @param path The path to the file to check
 * @return Enumeration that represents either the type of file or a possible parsing error
 */
SIMPLNXCORE_EXPORT stl_constants::StlFileType DetermineStlFileType(const fs::path& path);

/**
 * @brief Reads the binary STL header and checks the file length and mesh size before allocation.
 *
 * The little-endian count can represent up to 4,294,967,295 triangles. The file must
 * contain a complete record for each triangle, and the temporary vertex array must
 * fit the platform's address range.
 *
 * Each 50-byte record ends with a two-byte attribute count. The reader skips
 * attribute bytes only when the file has room beyond the fixed records. It ignores
 * these counts for Magics and VXelements files, which use the field for other data.
 *
 * @param path The path to the input STL file
 * @return StlFileCheck struct. Check @c error before using any other member.
 */
SIMPLNXCORE_EXPORT stl_constants::StlFileCheck SanityCheckFile(const fs::path& path);

/**
 * @brief A very basic function to convert a well behaved ASCII STL File into a binary STL file
 * @param inputPath The input ASCII STL File
 * @param outputPath The output Binary STL file
 */
SIMPLNXCORE_EXPORT void ConvertAsciiToBinaryStl(const std::filesystem::path& inputPath, const std::filesystem::path& outputPath);

} // namespace stl_utilities

namespace read_stl_file_detail
{
/**
 * @brief First face slot and coordinate slot for a triangle.
 * @pre The triangle index is within the supported STL triangle count.
 */
struct TriangleOffsets
{
  /**
   * @brief Calculates the first face and coordinate slots for a triangle.
   * @param triangleIndex Zero-based triangle index.
   */
  constexpr explicit TriangleOffsets(usize triangleIndex)
  : face(triangleIndex * 3)
  , coordinate(triangleIndex * 9)
  {
  }

  usize face;
  usize coordinate;
};
} // namespace read_stl_file_detail
} // namespace nx::core
