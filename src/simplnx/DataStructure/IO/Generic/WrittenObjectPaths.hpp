#pragma once

#include "simplnx/DataStructure/DataObject.hpp"

#include <map>
#include <string>

namespace nx::core
{
/**
 * @brief Maps source object IDs to the HDF5 path where each object was first written in a completed file.
 *
 * Only importable objects are listed. An object written at a second path is a hard link to its first one. A
 * NeighborList's counts dataset is not listed: its list dataset names it in the "Linked NumNeighbors Dataset"
 * attribute.
 */
using WrittenObjectPathsType = std::map<DataObject::IdType, std::string>;
} // namespace nx::core
