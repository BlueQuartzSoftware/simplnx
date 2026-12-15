#pragma once

#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"

namespace nx::core::hdf5
{
/**
 * @brief The HDF5::DataIOManager class stores and returns the corresponding IO class for HDF5.
 */
class SIMPLNX_EXPORT DataIOManager : public IDataIOManager
{
public:
  /**
   * @brief Constructs a DataIOManager and adds core IO classes.
   */
  DataIOManager();
  ~DataIOManager() noexcept override;
  DataIOManager(const DataIOManager&) = default;
  DataIOManager(DataIOManager&&) = default;
  DataIOManager& operator=(const DataIOManager&) = default;
  DataIOManager& operator=(DataIOManager&&) = default;

  /**
   * @brief Returns the format name for the IDataIOManager as a string.
   * @return std::string
   */
  std::string formatName() const override;

private:
  /**
   * @brief Adds all core simplnx DataObject IO classes.
   */
  void addCoreFactories();

  FactoryCollectionType m_FactoryCollection;
};
} // namespace nx::core::hdf5
