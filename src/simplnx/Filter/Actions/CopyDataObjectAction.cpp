#include "CopyDataObjectAction.hpp"

#include "simplnx/Common/StringLiteralFormatting.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"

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

  if(CopyDataObject(*sourcePtr, newPath(), mode) == nullptr)
  {
    return MakeErrorResult(-5102, fmt::format("{}Failed to copy data from '{}' to '{}'", k_Prefix, path().toString(), newPath().toString()));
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
