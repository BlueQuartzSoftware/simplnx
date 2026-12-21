#include "CopyDataObjectAction.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/IArray.hpp"

#include "simplnx/Common/StringLiteralFormatting.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Utilities/DataGroupUtilities.hpp"

#include <fmt/core.h>

#include <utility>

using namespace nx::core;

namespace nx::core
{
CopyDataObjectAction::CopyDataObjectAction(DataPath path, const DataPath& newPath, const std::vector<DataPath>& allCreatedPaths)
: IDataCreationAction(newPath)
, m_Path(std::move(path))
, m_NewPath(newPath)
, m_AllCreatedPaths(allCreatedPaths)
{
}

CopyDataObjectAction::~CopyDataObjectAction() noexcept = default;

Result<> CopyDataObjectAction::apply(DataStructure& dataStructure, Mode mode) const
{
  static constexpr StringLiteralType k_Prefix = "CopyDataObjectAction: ";

  auto* sourcePtr = dataStructure.getData(path());
  if(sourcePtr == nullptr)
  {
    return MakeErrorResult(-5100, fmt::format("{}Cannot find data object at path '{}'", k_Prefix, path().toString()));
  }
  if(dataStructure.getData(newPath()) != nullptr)
  {
    return MakeErrorResult(-5101, fmt::format("{}Data already exists at path '{}'", k_Prefix, newPath().toString()));
  }

  if(mode == Mode::Preflight)
  {
    const auto preview = dataStructure.insertArrayPreview(path(), newPath(), DataStructure::PreviewPlacement::Copy);
    if(preview.has_value())
    {
      return *preview ? Result<>{} : MakeErrorResult(-5102, fmt::format("{}Failed to copy data from '{}' to '{}'", k_Prefix, path().toString(), newPath().toString()));
    }
  }
  auto copied = CopyDataObject(*sourcePtr, newPath(), mode);
  if(copied == nullptr)
  {
    return MakeErrorResult(-5102, fmt::format("{}Failed to copy data from '{}' to '{}'", k_Prefix, path().toString(), newPath().toString()));
  }

  // A copy may be created in a different mode than its source.
  const auto setMode = [mode](IArray& array) {
    if(array.hasDeferredStore() && array.m_DeferredStore->allocate != (mode == Mode::Execute))
    {
      auto plan = std::make_shared<IArray::DeferredStore>(*array.m_DeferredStore);
      plan->allocate = mode == Mode::Execute;
      array.m_DeferredStore = std::move(plan);
    }
  };
  if(auto* arrayPtr = dynamic_cast<IArray*>(copied.get()); arrayPtr != nullptr)
  {
    setMode(*arrayPtr);
  }
  else if(auto* groupPtr = dynamic_cast<BaseGroup*>(copied.get()); groupPtr != nullptr)
  {
    for(const auto& child : groupPtr->findAllChildrenOfType<IArray>(true))
    {
      setMode(*child);
    }
  }
  return {};
}

IDataAction::UniquePointerType CopyDataObjectAction::clone() const
{
  return std::make_unique<CopyDataObjectAction>(path(), newPath(), getAllCreatedPaths());
}

const DataPath& CopyDataObjectAction::path() const
{
  return m_Path;
}

const DataPath& CopyDataObjectAction::newPath() const
{
  return m_NewPath;
}

std::vector<DataPath> CopyDataObjectAction::getAllCreatedPaths() const
{
  return m_AllCreatedPaths;
}
} // namespace nx::core
