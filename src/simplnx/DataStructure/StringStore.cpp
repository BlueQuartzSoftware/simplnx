#include "StringStore.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/StoreCopyUtilities.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <exception>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace nx::core
{
StringStore::StringStore(const ShapeType& tupleShape)
: m_TupleShape(TupleShapeType::FromStorage(tupleShape))
, m_Data(RequireTupleCount(m_TupleShape.getNumberOfTuples()))
{
}

StringStore::StringStore(std::vector<std::string> strings, const ShapeType& tupleShape)
: m_TupleShape(TupleShapeType::Scalar())
, m_Data(std::move(strings))
{
  // Preserve the constructor's invalid_argument contract for overflowing extents.
  try
  {
    m_TupleShape = TupleShapeType::FromStorage(tupleShape);
  } catch(const std::overflow_error& error)
  {
    throw std::invalid_argument(fmt::format("StringStore: {}", error.what()));
  }
  const usize count = RequireTupleCount(m_TupleShape.getNumberOfTuples());
  if(count != m_Data.size())
  {
    throw std::invalid_argument(fmt::format("StringStore: tuple shape [{}] holds {} tuples, but the string count is {}", fmt::join(tupleShape, ", "), count, m_Data.size()));
  }
}

StringStore::~StringStore() = default;

const TupleShapeType& StringStore::getTupleShape() const
{
  return m_TupleShape;
}

Result<> StringStore::resizeTuples(const ShapeType& tupleShape)
{
  try
  {
    auto newTupleShape = TupleShapeType::FromStorage(tupleShape);
    const usize numTuples = RequireTupleCount(newTupleShape.getNumberOfTuples());
    m_Data.resize(numTuples);
    m_TupleShape = std::move(newTupleShape);
  } catch(const std::exception& exception)
  {
    return MakeErrorResult(-6035, fmt::format("StringStore resize to shape [{}] failed: {}", fmt::join(tupleShape, ", "), exception.what()));
  }
  return {};
}

usize StringStore::size() const
{
  return RequireTupleCount(m_TupleShape.getNumberOfTuples());
}

bool StringStore::empty() const
{
  return size() == 0;
}

StringStore::reference StringStore::operator[](usize index)
{
  return m_Data[index];
}
StringStore::const_reference StringStore::operator[](usize index) const
{
  return m_Data[index];
}
StringStore::const_reference StringStore::at(usize index) const
{
  return getValue(index);
}

StringStore::const_reference StringStore::getValue(usize index) const
{
  return m_Data.at(index);
}

void StringStore::setValue(usize index, const value_type& value)
{
  m_Data.at(index) = value;
}

std::unique_ptr<AbstractStringStore> StringStore::deepCopy(const std::string& destinationFormat) const
{
  return CopyStringStore(*this, destinationFormat);
}

StringStore& StringStore::operator=(const std::vector<std::string>& values)
{
  m_Data = values;
  m_TupleShape = TupleShapeType({values.size()});
  return *this;
}
} // namespace nx::core
