#pragma once

#include "simplnx/DataStructure/DataStore.hpp"

namespace nx::core::unit_test
{
/** Test input with a known component count and no resolved tuple dimensions or readable values. */
template <typename T>
class PendingDataStore final : public DataStore<T>
{
public:
  explicit PendingDataStore(usize components = 1)
  : DataStore<T>({0}, {components}, std::nullopt)
  {
  }

  const TupleShapeType& getTupleShape() const override
  {
    return m_Shape;
  }

private:
  TupleShapeType m_Shape = TupleShapeType::ExecutionDependent();
};
} // namespace nx::core::unit_test
