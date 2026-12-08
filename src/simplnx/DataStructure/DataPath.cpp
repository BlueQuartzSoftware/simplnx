#include "DataPath.hpp"

#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataObject.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <stdexcept>

using namespace nx::core;

namespace nx::core
{
DataPath::DataPath() = default;

DataPath::DataPath(std::vector<std::string> path)
{
  for(const auto& item : path)
  {
    if(item.empty())
    {
      continue;
    }
    if(!DataObject::IsValidName(item))
    {
      throw std::invalid_argument(fmt::format("DataPath: Invalid DataObject name - [{}]. One of the DataObject names contains the '/' character.", fmt::join(path, ",")));
    }
    m_Path.push_back(item);
  }
}

DataPath::DataPath(const DataPath& rhs) = default;

DataPath::DataPath(DataPath&& rhs) noexcept = default;

DataPath& DataPath::operator=(const DataPath& rhs) = default;

DataPath& DataPath::operator=(DataPath&& rhs) noexcept = default;

DataPath::~DataPath() noexcept = default;

std::optional<DataPath> DataPath::FromString(std::string_view inputPath, char delimiter)
{
  if(inputPath.empty())
  {
    return DataPath{};
  }
  if(inputPath.size() == 1 && inputPath[0] == delimiter)
  {
    return DataPath{};
  }
  auto parts = string_utilities::Split(inputPath, delimiter);
  if(parts.empty())
  {
    return DataPath{};
  }
  try
  {
    return DataPath(std::move(parts));
  } catch(const std::invalid_argument& exception)
  {
    return {};
  }
}

usize DataPath::getLength() const
{
  return m_Path.size();
}

bool DataPath::empty() const
{
  return m_Path.empty();
}

std::string DataPath::getTargetName() const
{
  if(empty())
  {
    return "";
  }
  return m_Path.back();
}

std::vector<std::string> DataPath::getPathVector() const
{
  return m_Path;
}

DataPath DataPath::getParent() const
{
  if(getLength() <= 1)
  {
    return {};
  }

  std::vector<std::string> parentPath(m_Path.cbegin(), m_Path.cend() - 1);
  return {(std::move(parentPath))};
}

DataPath DataPath::createChildPath(const std::string& name) const
{
  std::optional<DataPath> childDataPath = DataPath::FromString(name);
  if(!childDataPath.has_value() || childDataPath->empty())
  {
    throw std::invalid_argument(fmt::format("DataPath: The child name [{}] does not contain a DataObject name.", name));
  }
  auto subpath = childDataPath->m_Path;

  std::vector<std::string> path = m_Path;
  // path.insert(path.end(), subpath.begin(), subpath.end());
  path.push_back(std::move(subpath.back()));
  return {(std::move(path))};
}

DataPath DataPath::replaceName(const std::string& newName) const
{
  if(m_Path.empty())
  {
    return DataPath({newName});
  }
  std::vector<std::string> newPath = m_Path;
  newPath.back() = newName;
  return {(std::move(newPath))};
}

DataPath DataPath::replace(std::string_view symbol, std::string_view targetName) const
{
  std::vector<std::string> newPath = m_Path;
  std::ranges::replace(newPath, symbol, targetName);
  return {(std::move(newPath))};
}

std::optional<DataPath> DataPath::rebase(const DataPath& oldPrefix, const DataPath& newPrefix) const
{
  if(oldPrefix.getLength() > getLength() || !std::equal(oldPrefix.m_Path.cbegin(), oldPrefix.m_Path.cend(), m_Path.cbegin()))
  {
    return std::nullopt;
  }
  std::vector<std::string> rebased = newPrefix.m_Path;
  rebased.insert(rebased.end(), m_Path.cbegin() + static_cast<std::ptrdiff_t>(oldPrefix.getLength()), m_Path.cend());
  return DataPath(std::move(rebased));
}

bool DataPath::attemptRename(const DataPath& oldPath, const DataPath& newPath)
{
  std::optional<DataPath> rebased = rebase(oldPath, newPath);
  if(!rebased.has_value())
  {
    return false;
  }
  *this = std::move(rebased.value());
  return true;
}

bool DataPath::operator==(const DataPath& rhs) const
{
  return m_Path == rhs.m_Path;
}

bool DataPath::operator!=(const DataPath& rhs) const
{
  return !(*this == rhs);
}

bool DataPath::operator<(const DataPath& rhs) const
{
  return toString() < rhs.toString();
}

bool DataPath::operator>(const DataPath& rhs) const
{
  return toString() > rhs.toString();
}

const std::string& DataPath::operator[](usize index) const
{
  return m_Path.at(index);
}

std::string DataPath::toString(std::string_view div) const
{
  return fmt::format("{}", fmt::join(m_Path, div));
}
} // namespace nx::core
