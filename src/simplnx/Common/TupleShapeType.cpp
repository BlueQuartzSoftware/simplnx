#include "TupleShapeType.hpp"

#include "simplnx/Utilities/DataArrayUtilities.hpp"

#include <fmt/core.h>

#include <stdexcept>

using namespace nx::core;

TupleShapeType::TupleShapeType(const ShapeType& dimensions)
{
  auto result = Create(dimensions, "Tuple");
  if(result.invalid())
  {
    const auto& error = result.errors().front();
    if(error.code == k_EmptyDimensions)
    {
      throw std::invalid_argument(error.message);
    }
    throw std::overflow_error(error.message);
  }
  m_Known = std::move(result.value().m_Known);
}

Result<TupleShapeType> TupleShapeType::Create(const ShapeType& dimensions, const std::string& name)
{
  if(dimensions.empty())
  {
    return MakeErrorResult<TupleShapeType>(k_EmptyDimensions, fmt::format("The tuple shape for '{}' is empty. Supply at least one dimension.", name));
  }
  auto count = ComputeDimensionProduct(dimensions, name);
  if(count.invalid())
  {
    return ConvertInvalidResult<TupleShapeType>(std::move(count));
  }
  // Copy even rvalue inputs so a retained reference cannot change an extent behind the cached count.
  TupleShapeType shape;
  shape.m_Known = KnownShape{.dimensions = dimensions, .count = {count.value()}};
  return {std::move(shape)};
}
