#include "IArray.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/EmptyListStore.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/DataStructure/StringStore.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <fmt/format.h>

namespace nx::core
{
Result<> IArray::Declare(DataStructure& data, DeferredStore plan, ArrayType kind, std::optional<DataType> type, const ShapeType& components)
{
  const auto& path = plan.path;
  const auto parent = path.getParent();
  const auto parentId = data.getId(parent);
  if(path.empty() || (!parent.empty() && !parentId.has_value()) || data.containsData(path))
  {
    return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("Cannot declare '{}'. Select an unused array name under an existing parent.", path.toString()));
  }
  const auto name = path.getTargetName();
  std::shared_ptr<IArray> array;
  Result<> status;
  if(kind == ArrayType::StringArray)
  {
    std::shared_ptr<AbstractStringStore> store = EmptyStringStore::CreateDeferred();
    array.reset(new StringArray(data, name, store));
  }
  else
  {
    if(!type.has_value() || (*type == DataType::boolean && kind == ArrayType::NeighborListArray))
    {
      return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("Cannot declare '{}' with this data type.", path.toString()));
    }
    if(!plan.format.empty() && kind == ArrayType::NeighborListArray)
    {
      try
      {
        if(ValidateListStoreCopyFormat(plan.format) != plan.format)
        {
          return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("No list store for '{}' supports format '{}'.", path.toString(), plan.format));
        }
      } catch(const std::runtime_error& error)
      {
        return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("Cannot declare '{}': {}", path.toString(), error.what()));
      }
    }
    status = ExecuteDataFunction(
        [&]<class T>() -> Result<> {
          if(kind == ArrayType::NeighborListArray)
          {
            if constexpr(!std::is_same_v<T, bool>)
            {
              array.reset(new NeighborList<T>(data, name, EmptyListStore<T>::CreateDeferred()));
            }
            return {};
          }
          if(components.empty())
          {
            return MakeErrorResult(-262, "CreateArray: Component Shape was empty. Please set the number of components.");
          }
          auto count = ComputeDimensionProduct(components, path.toString());
          if(count.invalid())
          {
            return ConvertResult(std::move(count));
          }
          if(count.value() == 0 && plan.allocate)
          {
            return MakeErrorResult(-263, "CreateArray: Number of components is ZERO. Please set the number of components.");
          }
          if(!plan.fill.empty())
          {
            auto conversion = string_interpretation_utilities::Convert<T>(plan.fill);
            if(conversion.invalid())
            {
              return ConvertResult(std::move(conversion));
            }
          }
          if(!plan.format.empty())
          {
            auto format = ValidateNumericStorageFormat(plan.format);
            if(format.invalid())
            {
              return ConvertResult(std::move(format));
            }
            if(format.value().empty() && plan.format != Preferences::k_InMemoryFormat.str())
            {
              return MakeErrorResult(TupleShapeType::k_InvalidArray, fmt::format("No numeric store for '{}' supports format '{}'.", path.toString(), plan.format));
            }
          }
          array.reset(new DataArray<T>(data, name, EmptyDataStore<T>::CreateDeferred(components, plan.format)));
          return {};
        },
        *type);
    if(status.invalid())
    {
      return status;
    }
  }
  array->m_DeferredStore = std::make_shared<DeferredStore>(std::move(plan));
  if(!AttemptToAddObject(data, array, parent.empty() ? std::nullopt : parentId))
  {
    return MakeErrorResult(TupleShapeType::k_UnresolvedCount, fmt::format("Cannot declare '{}' under a parent with incompatible tuple dimensions.", array->m_DeferredStore->path.toString()));
  }
  return status;
}

std::shared_ptr<DataObject> IArray::copyDeferred(const DataPath& destination)
{
  // A structural copy cannot infer permission to defer a matrix comparison from the source's
  // allocation mode. Only explicit preflight actions can preview that placement.
  const auto* matrixPtr = getDataStructureRef().getDataAs<AttributeMatrix>(destination.getParent());
  if(matrixPtr != nullptr && matrixPtr->getNumberOfTuples().has_value())
  {
    return nullptr;
  }
  auto plan = *m_DeferredStore;
  plan.path = destination;
  std::optional<DataType> type;
  if(const auto* numericPtr = dynamic_cast<const IDataArray*>(this); numericPtr != nullptr)
  {
    type = numericPtr->getDataType();
  }
  else if(const auto* listsPtr = dynamic_cast<const INeighborList*>(this); listsPtr != nullptr)
  {
    type = listsPtr->getDataType();
  }
  auto& data = getDataStructureRef();
  const auto result = Declare(data, std::move(plan), getArrayType(), type, getComponentShape());
  if(result.invalid())
  {
    return nullptr;
  }
  auto copy = data.getSharedData(destination);
  if(const auto* sourcePtr = dynamic_cast<const INeighborList*>(this); sourcePtr != nullptr)
  {
    data.getDataRefAs<INeighborList>(destination).setNumNeighborsArrayName(sourcePtr->getNumNeighborsArrayName());
  }
  return copy;
}

Result<IArray::PublishStoreType> IArray::prepareStore(const TupleShapeType& shape, uint64& reservedBytes)
{
  auto& data = getDataStructureRef();
  const auto count = shape.getNumberOfTuples();
  const bool allocate = count.has_value() && m_DeferredStore != nullptr && m_DeferredStore->allocate;
  DataPath path;
  if(allocate)
  {
    // Follow the original parent through a leaf rename. A sole surviving path is unambiguous after a move.
    path = m_DeferredStore->path.replaceName(getName());
    if(data.getData(path) != this)
    {
      const auto paths = getDataPaths();
      if(paths.size() != 1)
      {
        return MakeErrorResult<PublishStoreType>(TupleShapeType::k_InvalidArray,
                                                 fmt::format("Cannot determine the storage path for '{}'. Preserve its creating path or a single surviving path.", getName()));
      }
      path = paths.front();
    }
  }
  try
  {
    if(auto* stringsPtr = dynamic_cast<StringArray*>(this); stringsPtr != nullptr)
    {
      std::shared_ptr<AbstractStringStore> store;
      if(!count.has_value())
      {
        store = EmptyStringStore::CreateDeferred();
      }
      else if(allocate)
      {
        if(count->value > std::vector<std::string>().max_size())
        {
          return MakeErrorResult<PublishStoreType>(dimension_conversion::k_StringCapacity, fmt::format("The string count for '{}' exceeds storage capacity.", path.toString()));
        }
        store = std::make_shared<StringStore>(std::vector<std::string>(count->value, m_DeferredStore->fill), shape.requireDimensions());
      }
      else
      {
        store = std::make_shared<EmptyStringStore>(shape.requireDimensions());
      }
      return {PublishStoreType{[stringsPtr, replacement = std::move(store)] { stringsPtr->setStore(replacement); }}};
    }
    if(auto* listsPtr = dynamic_cast<INeighborList*>(this); listsPtr != nullptr)
    {
      return ExecuteDataFunction(
          [&]<class T>() -> Result<PublishStoreType> {
            if constexpr(std::is_same_v<T, bool>)
            {
              return MakeErrorResult<PublishStoreType>(TupleShapeType::k_InvalidArray, "Boolean neighbor lists are unsupported.");
            }
            else
            {
              auto& owner = dynamic_cast<NeighborList<T>&>(*this);
              std::shared_ptr<AbstractListStore<T>> store;
              if(!count.has_value())
              {
                store = EmptyListStore<T>::CreateDeferred();
              }
              else if(allocate)
              {
                const auto& dims = shape.requireDimensions();
                (void)CalculateStoreCopyBytes(dims, {1}, sizeof(T));
                store = data_store_utilities::CreateListStore<T>(data, path, dims, IDataAction::Mode::Execute, m_DeferredStore->format);
                if(!store || store->getTupleShape().compareShape(shape) != ShapeComparison::Equal)
                {
                  return MakeErrorResult<PublishStoreType>(-5802, fmt::format("Cannot prepare neighbor lists for '{}'.", path.toString()));
                }
              }
              else
              {
                store = std::make_shared<EmptyListStore<T>>(shape.requireDimensions());
              }
              return {PublishStoreType{[&owner, replacement = std::move(store)] { owner.setStore(replacement); }}};
            }
          },
          listsPtr->getDataType());
    }
    auto& numeric = dynamic_cast<IDataArray&>(*this);
    return ExecuteDataFunction(
        [&]<class T>() -> Result<PublishStoreType> {
          auto& owner = dynamic_cast<DataArray<T>&>(numeric);
          std::shared_ptr<AbstractDataStore<T>> store;
          Result<> status;
          if(!count.has_value())
          {
            store = EmptyDataStore<T>::CreateDeferred(owner.getComponentShape(), owner.getDataFormat());
          }
          else if(allocate)
          {
            const auto& plan = *m_DeferredStore;
            status = array_creation_utilities::PrepareNumericStore<T>(data, shape.requireDimensions(), owner.getComponentShape(), path, IDataAction::Mode::Execute, plan.format, plan.fill,
                                                                      plan.chunk_shape, plan.initialization, reservedBytes, store);
            if(status.invalid())
            {
              return ConvertInvalidResult<PublishStoreType>(std::move(status));
            }
          }
          else
          {
            auto metadata = EmptyDataStore<T>::Create(shape.requireDimensions(), owner.getComponentShape(), owner.getDataFormat());
            if(metadata.invalid())
            {
              return ConvertInvalidResult<PublishStoreType>(std::move(metadata));
            }
            store = std::move(metadata.value());
            status = ConvertResult(std::move(metadata));
          }
          return ConvertResultTo(std::move(status), PublishStoreType{[&owner, replacement = std::move(store)]() mutable {
                                   // The factory and metadata constructors have already proved the store is non-null.
                                   owner.publishStore(std::move(replacement));
                                 }});
        },
        numeric.getDataType());
  } catch(const std::exception& error)
  {
    return MakeErrorResult<PublishStoreType>(-6035, fmt::format("Cannot prepare storage for '{}': {}", getName(), error.what()));
  }
}

Result<> IArray::resolveStore(const ShapeType& tupleShape)
{
  auto shape = TupleShapeType::Create(tupleShape, getName());
  if(shape.invalid())
  {
    return ConvertResult(std::move(shape));
  }
  for(const auto parentId : getParentIds())
  {
    const auto* matrixPtr = getDataStructureRef().getDataAs<AttributeMatrix>(parentId);
    if(matrixPtr != nullptr && matrixPtr->getShape().compareTupleCount(shape.value()) != ShapeComparison::Equal)
    {
      return MakeErrorResult(TupleShapeType::k_CountMismatch, fmt::format("Resize the parent matrix '{}' to determine the rows of '{}'.", matrixPtr->getName(), getName()));
    }
  }
  uint64 reservedBytes = 0;
  auto prepared = prepareStore(shape.value(), reservedBytes);
  if(prepared.valid())
  {
    prepared.value()();
    m_DeferredStore.reset();
  }
  return ConvertResult(std::move(prepared));
}
} // namespace nx::core
