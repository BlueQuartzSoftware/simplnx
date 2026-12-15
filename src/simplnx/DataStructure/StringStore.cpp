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
: m_TupleShape(tupleShape.cbegin(), tupleShape.cend())
, m_NumTuples(std::accumulate(m_TupleShape.cbegin(), m_TupleShape.cend(), static_cast<size_t>(1), std::multiplies<>()))
, m_Data(m_NumTuples)
{
}

StringStore::StringStore(std::vector<std::string> strings, const ShapeType& tupleShape)
: m_TupleShape(tupleShape.cbegin(), tupleShape.cend())
, m_NumTuples(strings.size())
, m_Data(std::move(strings))
{
  // An unchecked product can wrap to the string count, so check for overflow first.
  const Result<usize> countResult = ComputeDimensionProduct(tupleShape, "StringStore tuple shape");
  if(countResult.invalid())
  {
    throw std::invalid_argument(fmt::format("StringStore: {}", countResult.errors().front().message));
  }
  const usize count = countResult.value();
  if(count != m_NumTuples)
  {
    throw std::invalid_argument(fmt::format("StringStore: tuple shape [{}] holds {} tuples, but the string count is {}", fmt::join(tupleShape, ", "), count, m_NumTuples));
  }
}

StringStore::~StringStore() = default;

StringStore::StringStore(StringStore&& other) noexcept(false)
: StringStore(ShapeType{0})
{
  *this = std::move(other);
}

StringStore& StringStore::operator=(StringStore&& other) noexcept
{
  m_TupleShape.swap(other.m_TupleShape);
  std::swap(m_NumTuples, other.m_NumTuples);
  m_Data.swap(other.m_Data);
  return *this;
}

usize StringStore::getNumberOfTuples() const
{
  return m_NumTuples;
}

const ShapeType& StringStore::getTupleShape() const
{
  return m_TupleShape;
}

Result<> StringStore::resizeTuples(const ShapeType& tupleShape)
{
  try
  {
    ShapeType newTupleShape = tupleShape;
    const usize numTuples = std::accumulate(newTupleShape.cbegin(), newTupleShape.cend(), static_cast<usize>(1), std::multiplies<>());
    m_Data.resize(numTuples);
    m_TupleShape = std::move(newTupleShape);
    m_NumTuples = numTuples;
  } catch(const std::exception& exception)
  {
    return MakeErrorResult(-6035, fmt::format("StringStore resize to shape [{}] failed: {}", fmt::join(tupleShape, ", "), exception.what()));
  }
  return {};
}

usize StringStore::size() const
{
  return m_NumTuples;
}

bool StringStore::empty() const
{
  return m_NumTuples == 0;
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
  m_TupleShape = ShapeType{values.size()};
  return *this;
}
} // namespace nx::core
