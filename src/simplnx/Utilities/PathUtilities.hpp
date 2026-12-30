#pragma once

#include "simplnx/simplnx_export.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace nx::core::file_utilities
{
/** @brief Encodes a native filesystem path as UTF-8, preserving its separators. */
SIMPLNX_EXPORT std::string PathToUtf8(const std::filesystem::path& path);

/** @brief Constructs a native filesystem path from UTF-8 text. */
SIMPLNX_EXPORT std::filesystem::path PathFromUtf8(std::string_view text);
} // namespace nx::core::file_utilities
