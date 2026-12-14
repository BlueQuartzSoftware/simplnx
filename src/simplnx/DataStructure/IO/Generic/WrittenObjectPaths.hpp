#pragma once

#include "simplnx/DataStructure/DataObject.hpp"

#include <map>
#include <string>

namespace nx::core
{
/** @brief The first path written for an object and the companion dataset of a NeighborList. */
struct WrittenObjectPath
{
  std::string path;
  std::string counts_path; ///< Empty for objects without a counts dataset.
};

/** @brief Maps source object IDs to paths in a completed file. Hard links share one entry. */
using WrittenObjectPaths = std::map<DataObject::IdType, WrittenObjectPath>;
} // namespace nx::core
