#include "CreateNeighborListAction.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"

#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <fmt/core.h>

using namespace nx::core;

namespace nx::core
{
CreateNeighborListAction::CreateNeighborListAction(DataType type, TupleShapeType tupleShape, const DataPath& path, std::string dataFormat)
: IDataCreationAction(path)
, m_Type(type)
, m_TupleShape(std::move(tupleShape))
, m_DataFormat(std::move(dataFormat))
{
}

CreateNeighborListAction::~CreateNeighborListAction() noexcept = default;

Result<> CreateNeighborListAction::apply(DataStructure& dataStructure, Mode mode) const
{
  if(!m_TupleShape.getNumberOfTuples().has_value())
  {
    return IArray::Declare(dataStructure, {.path = getCreatedPath(), .allocate = mode == Mode::Execute, .format = m_DataFormat}, IArray::ArrayType::NeighborListArray, m_Type, {1});
  }

  // CreateNeighbors applies the requested format and resolver. An empty format
  // selects automatic resolution.
  const auto parentPath = getCreatedPath().getParent();
  if(auto result = array_creation_utilities::ValidateTupleParent(dataStructure.getData(parentPath), parentPath); result.invalid())
  {
    return result;
  }
  switch(m_Type)
  {
  case DataType::int8: {
    return CreateNeighbors<int8>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::uint8: {
    return CreateNeighbors<uint8>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::int16: {
    return CreateNeighbors<int16>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::uint16: {
    return CreateNeighbors<uint16>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::int32: {
    return CreateNeighbors<int32>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::uint32: {
    return CreateNeighbors<uint32>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::int64: {
    return CreateNeighbors<int64>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::uint64: {
    return CreateNeighbors<uint64>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::float32: {
    return CreateNeighbors<float32>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  case DataType::float64: {
    return CreateNeighbors<float64>(dataStructure, m_TupleShape.requireDimensions(), getCreatedPath(), mode, m_DataFormat);
  }
  default:
    throw std::runtime_error(fmt::format("CreateNeighborListAction: Invalid Numeric Type '{}'", to_underlying(m_Type)));
  }
}

IDataAction::UniquePointerType CreateNeighborListAction::clone() const
{
  return std::make_unique<CreateNeighborListAction>(m_Type, m_TupleShape, getCreatedPath(), m_DataFormat);
}

DataType CreateNeighborListAction::type() const
{
  return m_Type;
}

const TupleShapeType& CreateNeighborListAction::tupleShape() const
{
  return m_TupleShape;
}

DataPath CreateNeighborListAction::path() const
{
  return getCreatedPath();
}

std::vector<DataPath> CreateNeighborListAction::getAllCreatedPaths() const
{
  return {getCreatedPath()};
}

std::string CreateNeighborListAction::dataFormat() const
{
  return m_DataFormat;
}
} // namespace nx::core
