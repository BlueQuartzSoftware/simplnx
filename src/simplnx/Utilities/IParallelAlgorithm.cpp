#include "IParallelAlgorithm.hpp"

#include "simplnx/DataStructure/IDataStore.hpp"

#include <algorithm>

namespace
{
// -----------------------------------------------------------------------------
bool CheckStoresInMemory(const nx::core::IParallelAlgorithm::AlgorithmStoresType& stores)
{
  return std::ranges::none_of(stores, [](const auto* storePtr) { return storePtr != nullptr && storePtr->getStoreType() == nx::core::IDataStore::StoreType::OutOfCore; });
}

// -----------------------------------------------------------------------------
bool CheckArraysInMemory(const nx::core::IParallelAlgorithm::AlgorithmArraysType& arrays)
{
  return std::ranges::none_of(arrays, [](const auto* arrayPtr) { return arrayPtr != nullptr && arrayPtr->getIDataStoreRef().getStoreType() == nx::core::IDataStore::StoreType::OutOfCore; });
}
} // namespace

namespace nx::core
{
// -----------------------------------------------------------------------------
// Out-of-core stores do not support concurrent DataArray or IDataStore access.
// requireArraysInMemory() and requireStoresInMemory() disable parallel work for these stores.
IParallelAlgorithm::IParallelAlgorithm() = default;

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
bool IParallelAlgorithm::getParallelizationEnabled() const
{
  return m_RunParallel;
}

// -----------------------------------------------------------------------------
void IParallelAlgorithm::setParallelizationEnabled(bool doParallel)
{
#ifdef SIMPLNX_ENABLE_MULTICORE
  m_RunParallel = doParallel;
#endif
}
// -----------------------------------------------------------------------------
void IParallelAlgorithm::requireArraysInMemory(const AlgorithmArraysType& arrays)
{
  setParallelizationEnabled(getParallelizationEnabled() && CheckArraysInMemory(arrays));
}

// -----------------------------------------------------------------------------
void IParallelAlgorithm::requireStoresInMemory(const AlgorithmStoresType& stores)
{
  setParallelizationEnabled(getParallelizationEnabled() && ::CheckStoresInMemory(stores));
}
} // namespace nx::core
