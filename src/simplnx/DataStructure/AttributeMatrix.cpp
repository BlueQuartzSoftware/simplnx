#include "AttributeMatrix.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IArray.hpp"

#include <fmt/ranges.h>

#include <exception>

using namespace nx::core;

AttributeMatrix::AttributeMatrix(DataStructure& dataStructure, std::string name, TupleShapeType tupleShape)
: BaseGroup(dataStructure, std::move(name))
, m_TupleShape(std::move(tupleShape))
{
}

AttributeMatrix::AttributeMatrix(DataStructure& dataStructure, std::string name, TupleShapeType tupleShape, IdType importId)
: BaseGroup(dataStructure, std::move(name), importId)
, m_TupleShape(std::move(tupleShape))
{
}

AttributeMatrix::AttributeMatrix(const AttributeMatrix&) = default;

AttributeMatrix::AttributeMatrix(AttributeMatrix&&) noexcept = default;

AttributeMatrix::~AttributeMatrix() noexcept = default;

DataObject::Type AttributeMatrix::getDataObjectType() const
{
  return Type::AttributeMatrix;
}

BaseGroup::GroupType AttributeMatrix::getGroupType() const
{
  return GroupType::AttributeMatrix;
}

AttributeMatrix* AttributeMatrix::Create(DataStructure& dataStructure, std::string name, TupleShapeType tupleShape, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<AttributeMatrix>(new AttributeMatrix(dataStructure, std::move(name), std::move(tupleShape)));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

AttributeMatrix* AttributeMatrix::Import(DataStructure& dataStructure, std::string name, TupleShapeType tupleShape, IdType importId, const std::optional<IdType>& parentId)
{
  auto data = std::shared_ptr<AttributeMatrix>(new AttributeMatrix(dataStructure, std::move(name), std::move(tupleShape), importId));
  if(!AttemptToAddObject(dataStructure, data, parentId))
  {
    return nullptr;
  }
  return data.get();
}

std::shared_ptr<DataObject> AttributeMatrix::deepCopy(const DataPath& copyPath, CopyMode mode)
{
  auto& dataStruct = getDataStructureRef();
  // Insertion assigns the identifier for the copy.
  auto copy = std::shared_ptr<AttributeMatrix>(new AttributeMatrix(dataStruct, copyPath.getTargetName(), m_TupleShape));
  if(!dataStruct.containsData(copyPath) && dataStruct.insert(copy, copyPath.getParent()))
  {
    getDataMap().deepCopy(copyPath, mode);
    return copy;
  }
  return nullptr;
}

DataObject* AttributeMatrix::shallowCopy()
{
  return new AttributeMatrix(*this);
}

std::string AttributeMatrix::getTypeName() const
{
  return k_TypeName;
}

bool AttributeMatrix::canInsert(const DataObject* obj) const
{
  if(!BaseGroup::canInsert(obj))
  {
    return false;
  }

  const auto* arrayObjectPtr = dynamic_cast<const IArray*>(obj);

  if(arrayObjectPtr == nullptr)
  {
    return false;
  }

  const auto comparison = m_TupleShape.compareTupleCount(arrayObjectPtr->getTupleShape());
  if(comparison != ShapeComparison::Undetermined)
  {
    return comparison == ShapeComparison::Equal;
  }
  // Only a fresh declaration for this exact parent may defer the comparison.
  // During execution, only an unresolved matrix can take ownership of a pending child.
  const auto& plan = arrayObjectPtr->m_DeferredStore;
  return plan != nullptr && !arrayObjectPtr->getNumberOfTuples().has_value() && (!plan->allocate || !getNumberOfTuples().has_value()) && !getDataStructureRef().containsData(arrayObjectPtr->getId()) &&
         getDataStructureRef().getData(plan->path.getParent()) == this;
}

const TupleShapeType& AttributeMatrix::getShape() const
{
  return m_TupleShape;
}

TupleCountType AttributeMatrix::getNumberOfTuples() const
{
  return m_TupleShape.getNumberOfTuples();
}

Result<> AttributeMatrix::resizeTuples(ShapeType tupleShape)
{
  auto childArrays = findAllChildrenOfType<IArray>();
  if(!getNumberOfTuples().has_value())
  {
    auto shape = TupleShapeType::Create(tupleShape, getName());
    if(shape.invalid())
    {
      return ConvertResult(std::move(shape));
    }
    // Allocate every replacement before publishing the first one. A failed preparation releases
    // all temporary stores while the original metadata remains available to retry.
    std::vector<IArray::PublishStoreType> replacements;
    replacements.reserve(childArrays.size());
    uint64 reservedBytes = 0;
    Result<> status;
    for(const auto& child : childArrays)
    {
      if(!child->hasDeferredStore())
      {
        // A shared child may already have been resolved through a different matrix.
        if(child->getTupleShape().compareTupleCount(shape.value()) == ShapeComparison::Equal)
        {
          continue;
        }
        return MakeErrorResult(TupleShapeType::k_CountMismatch, fmt::format("The resolved rows of '{}' are incompatible with matrix '{}'.", child->getName(), getName()));
      }
      auto prepared = child->prepareStore(shape.value(), reservedBytes);
      if(prepared.invalid())
      {
        return MergeResults(std::move(status), ConvertResult(std::move(prepared)));
      }
      replacements.push_back(std::move(prepared.value()));
      status = MergeResults(std::move(status), ConvertResult(std::move(prepared)));
    }
    for(auto& publish : replacements)
    {
      publish();
    }
    for(const auto& child : childArrays)
    {
      child->m_DeferredStore.reset();
    }
    m_TupleShape = std::move(shape.value());
    return status;
  }
  try
  {
    m_TupleShape = TupleShapeType::FromStorage(tupleShape);
  } catch(const std::exception& error)
  {
    return MakeErrorResult(-6035, fmt::format("AttributeMatrix '{}' failed to resize to shape [{}]: {}", getName(), fmt::join(tupleShape, ", "), error.what()));
  }
  for(const auto& array : childArrays)
  {
    Result<> resizeResult = array->resizeTuples(tupleShape);
    if(resizeResult.invalid())
    {
      const std::vector<DataPath> childPaths = array->getDataPaths();
      const std::string childPath = childPaths.empty() ? array->getName() : childPaths.front().toString();
      for(Error& error : resizeResult.errors())
      {
        error.message = fmt::format("AttributeMatrix '{}' failed to resize child array '{}' to shape [{}]: {}", getName(), childPath, fmt::join(tupleShape, ", "), error.message);
      }
      return resizeResult;
    }
  }
  return {};
}

Result<> AttributeMatrix::validate() const
{
  Result<> result;
  auto childArrays = findAllChildrenOfType<IArray>();
  const auto numTuples = getNumberOfTuples();
  for(const auto& array : childArrays)
  {
    const auto childCount = array->getNumberOfTuples();
    if(!childCount.has_value() || !numTuples.has_value())
    {
      continue;
    }
    if(childCount->value != numTuples->value)
    {
      result = MergeResults(result, MakeErrorResult(-4701, fmt::format("AttributeMatrix '{}' has {} tuples but the contained IArray object '{}' has {} total tuples.", getName(), numTuples->value,
                                                                       array->getName(), childCount->value)));
    }
  }
  return result;
}
