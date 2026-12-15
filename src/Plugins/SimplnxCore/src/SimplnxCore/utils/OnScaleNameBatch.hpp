#pragma once

#include "simplnx/Common/Types.hpp"

#include <algorithm>

namespace nx::core::onscale_detail
{
inline constexpr usize k_ProgressScale = 10000;

struct NameBatch
{
  usize first_id = 0;
  usize count = 0;
};

/** Returns the next bounded group of positive IDs, or an empty group when complete. */
constexpr NameBatch NextNameBatch(usize namesWritten, usize maxId)
{
  constexpr usize k_NamesPerBatch = 1024;
  if(namesWritten >= maxId)
  {
    return {};
  }
  return {.first_id = namesWritten + 1, .count = std::min(k_NamesPerBatch, maxId - namesWritten)};
}

/** Scales name counts for progress reporting without rounding an unfinished export to 100%. */
constexpr usize NameProgress(usize namesWritten, usize maxId)
{
  if(namesWritten >= maxId)
  {
    return k_ProgressScale;
  }
  const auto scaled = static_cast<usize>((static_cast<float64>(namesWritten) / static_cast<float64>(maxId)) * static_cast<float64>(k_ProgressScale));
  return std::min(scaled, k_ProgressScale - 1);
}
} // namespace nx::core::onscale_detail
