#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"

#include "simplnx/Utilities/Parsing/HDF5/IO/H5DatasetIO.hpp"

namespace nx::core::hdf5::i_data_store_io
{
/**
 * @brief Reads the DataStore tuple shape from HDF5.
 * @param datasetReader Source HDF5 dataset.
 * @return Exact stored shape or an attribute-read error.
 */
Result<ShapeType> SIMPLNX_EXPORT ReadTupleShape(const nx::core::hdf5::H5DatasetIO& datasetReader);

/**
 * @brief Reads the DataStore component shape from HDF5.
 * @param datasetReader Source HDF5 dataset.
 * @return Exact stored shape or an attribute-read error.
 */
Result<ShapeType> SIMPLNX_EXPORT ReadComponentShape(const nx::core::hdf5::H5DatasetIO& datasetReader);
} // namespace nx::core::hdf5::i_data_store_io
