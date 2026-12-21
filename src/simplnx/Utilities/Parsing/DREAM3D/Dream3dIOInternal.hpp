#pragma once

#include "simplnx/Utilities/Parsing/DREAM3D/ImageMetadataImport.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/simplnx_export.hpp"

#include <memory>
#include <vector>

namespace nx::core
{
class DataStructure;
class IDataStoreFormatResolver;

namespace hdf5
{
class H5FileIO;
}

namespace dream3d
{
struct NeutralMetadataHandout;

#if SIMPLNX_BUILD_TESTS
/** @brief Stream operation to fail on the next XDMF write in this thread. */
enum class XdmfFailure
{
  None,
  Write,
  Close
};

/** @brief Sets a one-shot XDMF failure for tests. */
SIMPLNX_EXPORT void SetXdmfFailureForTesting(XdmfFailure failure);
#endif
} // namespace dream3d

namespace dream3d::detail
{
/**
 * @brief Imports metadata using one local policy throughout NX or legacy traversal.
 * @param fileReader Supplies the open file and its version.
 * @param resolver Supplies policy before any metadata factory runs.
 * @param metadata Records deferred image values and the source paths of relocated statistics arrays.
 * @return Metadata and original disk-import diagnostics.
 */
SIMPLNX_EXPORT Result<DataStructure> ImportMetadata(const hdf5::H5FileIO& fileReader, std::shared_ptr<const IDataStoreFormatResolver> resolver, NeutralMetadataHandout& metadata);

/**
 * @brief Materializes exact imported leaf paths from one open DREAM3D file.
 * @param preparedStructure Owns placeholders whose final plans are already recorded.
 * @param fileReader Supplies current or legacy stored values.
 * @param importedLeafPaths Identifies only the imported leaves from this file.
 * @return Finalizer and eager-load warnings or the first contextual error.
 */
SIMPLNX_EXPORT Result<> MaterializeImportedPaths(DataStructure& preparedStructure, const hdf5::H5FileIO& fileReader, const std::vector<DataPath>& importedLeafPaths);
} // namespace dream3d::detail
} // namespace nx::core
