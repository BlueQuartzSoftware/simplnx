#include "IDataStoreWritePreparation.hpp"

#include "simplnx/DataStructure/IDataStore.hpp"

namespace nx::core
{
IDataStoreWritePreparation::~IDataStoreWritePreparation() noexcept = default;

Result<> PrepareStoreForWrite(IDataStore& destination)
{
  if(auto* preparationPtr = dynamic_cast<IDataStoreWritePreparation*>(&destination); preparationPtr != nullptr)
  {
    return preparationPtr->prepareForWrite();
  }
  return {};
}
} // namespace nx::core
