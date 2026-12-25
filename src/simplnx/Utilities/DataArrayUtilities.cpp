#include "DataArrayUtilities.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/INodeGeometry3D.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Actions/CreateNeighborListAction.hpp"
#include "simplnx/Filter/Actions/CreateStringArrayAction.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelTaskAlgorithm.hpp"
#include "simplnx/Utilities/StringInterpretationUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"
#include "simplnx/Utilities/TemplateHelpers.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>
#include <system_error>
#include <utility>

#include <fmt/format.h>
#include <nonstd/span.hpp>

using namespace nx::core;

namespace
{
/**
 * @brief Replaces one numeric array with resolver-selected storage and a new tuple shape.
 * @tparam T Specifies the array value type.
 * @param dataStructure Owns the array.
 * @param dataPath Identifies the array to replace.
 * @param tupleShape Specifies the new tuple shape.
 * @param mode Selects preflight or execution behavior.
 * @param inputDataArray Supplies the component shape before removal.
 * @return Array-creation result.
 *
 * The original array is removed before replacement creation. A creation failure
 * leaves dataPath absent.
 */
template <class T>
Result<> ReplaceArray(DataStructure& dataStructure, const DataPath& dataPath, const ShapeType& tupleShape, IDataAction::Mode mode, const IDataArray& inputDataArray)
{
  auto& castInputArray = dynamic_cast<const DataArray<T>&>(inputDataArray);
  const ShapeType componentShape = castInputArray.getDataStoreRef().getComponentShape();
  dataStructure.removeData(dataPath);
  return array_creation_utilities::CreateArray<T>(dataStructure, tupleShape, componentShape, dataPath, mode);
}

/**
 * @struct InitializeNeighborListFunctor
 * @brief Dispatches creation of an empty final list for one neighbor value type.
 */
struct InitializeNeighborListFunctor
{
  /**
   * @brief Replaces the final tuple with an empty list.
   * @tparam T Specifies the neighbor value type.
   * @param iNeighborList Supplies the runtime-validated neighbor list.
   */
  template <typename T>
  void operator()(INeighborList* iNeighborList)
  {
    auto* neighborListPtr = dynamic_cast<NeighborList<T>*>(iNeighborList);
    neighborListPtr->setList(RequireTupleCount(neighborListPtr->getNumberOfTuples()) - 1, typename NeighborList<T>::SharedVectorType(new typename NeighborList<T>::VectorType));
  }
};

/**
 * @struct CreateDefaultValueDataArrayFunctor
 * @brief Creates and fills one resolver-selected numeric array.
 */
struct CreateDefaultValueDataArrayFunctor
{
  /**
   * @brief Converts one default value and creates a filled array.
   * @tparam T Specifies the numeric value type.
   * @param destDataStructure Receives the array.
   * @param name Specifies the array name.
   * @param tupleShape Specifies tuple dimensions.
   * @param componentShape Specifies component dimensions.
   * @param defaultValue Supplies the value as text.
   * @param parentId Identifies an optional parent object.
   * @return Created array, or a conversion, parent, allocation, or insertion error.
   *
   * If a parent has multiple paths, the first data-structure path selects storage resolution.
   */
  template <typename T>
  Result<IArray*> operator()(DataStructure& destDataStructure, const std::string& name, const ShapeType& tupleShape, const ShapeType& componentShape, const std::string& defaultValue,
                             const std::optional<DataObject::IdType> parentId)
  {
    auto result = string_interpretation_utilities::Convert<T>(defaultValue);
    if(result.invalid())
    {
      return ConvertResultTo<IArray*>(ConvertResult(std::move(result)), {});
    }

    DataPath arrayPath({name});
    if(parentId.has_value())
    {
      const std::vector<DataPath> parentPaths = destDataStructure.getDataPathsForId(*parentId);
      if(parentPaths.empty())
      {
        return MakeErrorResult<IArray*>(-1053, fmt::format("Unable to resolve the parent path while creating default-initialized data array '{}'.", name));
      }
      arrayPath = parentPaths.front().createChildPath(name);
    }

    auto dataStore = data_store_utilities::CreateDataStore<T>(destDataStructure, arrayPath, tupleShape, componentShape);
    if(dataStore == nullptr)
    {
      return MakeErrorResult<IArray*>(-1054, fmt::format("Unable to allocate storage for default-initialized data array '{}'.", name));
    }
    dataStore->fill(result.value());
    auto* newDataArrayPtr = DataArray<T>::Create(destDataStructure, name, std::move(dataStore), parentId);
    if(newDataArrayPtr == nullptr)
    {
      return MakeErrorResult<IArray*>(-1055, fmt::format("Unable to insert default-initialized data array '{}'.", name));
    }
    return {newDataArrayPtr};
  }
};

/**
 * @struct CreateDefaultValueNeighborListFunctor
 * @brief Creates an empty NeighborList for one runtime value type.
 */
struct CreateDefaultValueNeighborListFunctor
{
  /**
   * @brief Creates one NeighborList.
   * @tparam T Specifies the neighbor value type.
   * @param destDataStructure Receives the list.
   * @param name Specifies the list name.
   * @param tupleShape Specifies tuple dimensions.
   * @param parentId Identifies an optional parent object.
   * @return Created list pointer.
   */
  template <typename T>
  Result<IArray*> operator()(DataStructure& destDataStructure, const std::string& name, const ShapeType& tupleShape, const std::optional<DataObject::IdType> parentId)
  {
    auto newNeighborListPtr = NeighborList<T>::Create(destDataStructure, name, tupleShape, parentId);
    return {newNeighborListPtr};
  }
};
} // namespace

namespace nx::core
{
Result<> ValidateCellTupleCount(const IGridGeometry& geometry, const DataPath& geometryPath, usize tupleCount, const DataPath& dataPath, int32 errorCode)
{
  const usize cellCount = geometry.getNumberOfCells();
  if(tupleCount != cellCount)
  {
    return MakeErrorResult(errorCode, fmt::format("The selected data '{}' has {} tuples, but the selected grid geometry '{}' has {} cells. Select data with one tuple per geometry cell.",
                                                  dataPath.toString(), tupleCount, geometryPath.toString(), cellCount));
  }
  return {};
}

Result<> ValidateCellTupleCount(const IGridGeometry& geometry, const DataPath& geometryPath, TupleCountType tupleCount, const DataPath& dataPath, int32 errorCode)
{
  if(!tupleCount.has_value())
  {
    return {};
  }
  return ValidateCellTupleCount(geometry, geometryPath, tupleCount->value, dataPath, errorCode);
}

Result<> ValidateCellTupleCount(const DataStructure& dataStructure, const DataPath& geometryPath, const std::vector<DataPath>& dataPaths, int32 errorCode)
{
  const auto& geometry = dataStructure.getDataRefAs<IGridGeometry>(geometryPath);
  for(const auto& dataPath : dataPaths)
  {
    const auto& array = dataStructure.getDataRefAs<IArray>(dataPath);
    if(auto result = ValidateCellTupleCount(geometry, geometryPath, array.getNumberOfTuples(), dataPath, errorCode); result.invalid())
    {
      return result;
    }
  }
  return {};
}

Result<> ValidateSameTupleCount(const DataStructure& dataStructure, const std::vector<NamedArrayPath>& arrays, int32 errorCode)
{
  std::vector<TupleCountType> tupleCounts;
  tupleCounts.reserve(arrays.size());
  for(const auto& array : arrays)
  {
    const auto* arrayPtr = dataStructure.getDataAs<IArray>(array.path);
    if(arrayPtr == nullptr)
    {
      return MakeErrorResult(errorCode,
                             fmt::format("**{}** '{}' is not a DataArray, StringArray or NeighborList, so its tuple count cannot be compared. Select an array.", array.name, array.path.toString()));
    }
    tupleCounts.push_back(arrayPtr->getNumberOfTuples());
  }
  if(CompareTupleCounts(tupleCounts) != ShapeComparison::Different)
  {
    return {};
  }

  // Name every array, not only the first mismatch, so that one message shows which selection to change.
  std::string message;
  for(usize i = 0; i < arrays.size(); i++)
  {
    if(i > 0)
    {
      message += (i + 1 == arrays.size()) ? " and " : ", ";
    }
    message += fmt::format("**{}** '{}' has {} tuples", arrays[i].name, arrays[i].path.toString(), FormatTupleCount(tupleCounts[i]));
  }
  message += ". Select arrays with the same number of tuples.";
  return MakeErrorResult(errorCode, std::move(message));
}

Result<> ValidateSameTupleCount(const DataStructure& dataStructure, std::string_view parameterName, const std::vector<DataPath>& arrayPaths, int32 errorCode)
{
  std::vector<NamedArrayPath> arrays;
  arrays.reserve(arrayPaths.size());
  for(const auto& arrayPath : arrayPaths)
  {
    arrays.emplace_back(parameterName, arrayPath);
  }
  return ValidateSameTupleCount(dataStructure, arrays, errorCode);
}

Result<> ValidateMeshTupleCount(const DataStructure& dataStructure, const DataPath& geometryPath, const IDataArray& elementList, const AttributeMatrix* elementMatrixPtr, const DataPath& arrayPath,
                                int32 errorCode)
{
  return ValidateMeshTupleCounts(dataStructure, geometryPath, elementList, elementMatrixPtr, {&arrayPath, 1}, errorCode);
}

Result<> ValidateMeshTupleCounts(const DataStructure& dataStructure, const DataPath& geometryPath, const IDataArray& elementList, const AttributeMatrix* elementMatrixPtr,
                                 nonstd::span<const DataPath> arrayPaths, int32 errorCode)
{
  auto expected = elementList.getNumberOfTuples();
  if(!expected.has_value() && elementMatrixPtr != nullptr)
  {
    expected = elementMatrixPtr->getNumberOfTuples();
  }
  const DataPath* referencePtr = nullptr;
  for(const auto& path : arrayPaths)
  {
    const auto count = dataStructure.getDataRefAs<IArray>(path).getNumberOfTuples();
    if(!count.has_value())
    {
      continue;
    }
    if(!expected.has_value())
    {
      expected = count;
      referencePtr = &path;
    }
    else if(expected->value != count->value)
    {
      if(referencePtr != nullptr)
      {
        return MakeErrorResult(errorCode, fmt::format("Array '{}' has {} tuples and '{}' has {}. Select one tuple per entry in '{}' of geometry '{}' for both arrays.", referencePtr->toString(),
                                                      expected->value, path.toString(), count->value, elementList.getName(), geometryPath.toString()));
      }
      return MakeErrorResult(errorCode, fmt::format("The selected array '{}' has {} tuples. Geometry '{}' requires {} tuples, one per entry in '{}'.", path.toString(), count->value,
                                                    geometryPath.toString(), expected->value, elementList.getName()));
    }
  }
  return {};
}

bool IsChildOfAttributeMatrix(const DataStructure& dataStructure, const DataPath& arrayPath, const AttributeMatrix& attributeMatrix)
{
  if(arrayPath.getLength() < 2)
  {
    return false;
  }
  const auto parentId = dataStructure.getId(arrayPath.getParent());
  return parentId.has_value() && parentId.value() == attributeMatrix.getId();
}

Result<> ValidateArrayInGeometryCellData(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& arrayPath, int32 errorCode, std::string_view parameterName)
{
  const auto* gridGeomPtr = dataStructure.getDataAs<IGridGeometry>(geometryPath);
  if(gridGeomPtr == nullptr || gridGeomPtr->getCellData() == nullptr)
  {
    return MakeErrorResult(errorCode, fmt::format("**{}** DataArray '{}' requires a Cell Attribute Matrix in the selected grid geometry '{}'. Select a geometry with a Cell Attribute Matrix.",
                                                  parameterName, arrayPath.toString(), geometryPath.toString()));
  }
  if(!IsChildOfAttributeMatrix(dataStructure, arrayPath, *gridGeomPtr->getCellData()))
  {
    return MakeErrorResult(errorCode, fmt::format("**{}** DataArray '{}' must be in the Cell Attribute Matrix '{}' of the selected geometry '{}'. Select the DataArray from that Attribute Matrix.",
                                                  parameterName, arrayPath.toString(), gridGeomPtr->getCellDataPath().toString(), geometryPath.toString()));
  }
  return {};
}

Result<> ValidateArraysInGeometryCellData(const DataStructure& dataStructure, const DataPath& geometryPath, const std::vector<DataPath>& arrayPaths, int32 errorCode, std::string_view parameterName)
{
  const auto* gridGeomPtr = dataStructure.getDataAs<IGridGeometry>(geometryPath);
  if(gridGeomPtr == nullptr || gridGeomPtr->getCellData() == nullptr)
  {
    const std::string firstArray = arrayPaths.empty() ? "" : fmt::format(" DataArray '{}'", arrayPaths.front().toString());
    return MakeErrorResult(errorCode, fmt::format("**{}**{} requires a Cell Attribute Matrix in the selected grid geometry '{}'. Select a geometry with a Cell Attribute Matrix.", parameterName,
                                                  firstArray, geometryPath.toString()));
  }
  for(const auto& arrayPath : arrayPaths)
  {
    if(!IsChildOfAttributeMatrix(dataStructure, arrayPath, *gridGeomPtr->getCellData()))
    {
      return MakeErrorResult(errorCode, fmt::format("**{}** DataArray '{}' is not in the Cell Attribute Matrix '{}' of the selected geometry '{}'. "
                                                    "Only DataArrays in that Attribute Matrix are modified, so only they can be ignored.",
                                                    parameterName, arrayPath.toString(), gridGeomPtr->getCellDataPath().toString(), geometryPath.toString()));
    }
  }
  return {};
}

DataPath MapToGeometryCellDataPath(const DataPath& cellDataPath, const DataPath& arrayPath)
{
  return cellDataPath.createChildPath(arrayPath.getTargetName());
}

std::vector<DataPath> MapToGeometryCellDataPath(const DataPath& cellDataPath, const std::vector<DataPath>& arrayPaths)
{
  std::vector<DataPath> mappedPaths;
  mappedPaths.reserve(arrayPaths.size());
  for(const auto& arrayPath : arrayPaths)
  {
    mappedPaths.push_back(MapToGeometryCellDataPath(cellDataPath, arrayPath));
  }
  return mappedPaths;
}

Result<> ValidateFeatureAttributeMatrixNotElementData(const DataStructure& dataStructure, const DataPath& featureAttributeMatrixPath)
{
  const auto* featuresPtr = dataStructure.getDataAs<AttributeMatrix>(featureAttributeMatrixPath);
  for(const auto id : dataStructure.getAllDataObjectIds())
  {
    const auto* geometryPtr = dataStructure.getDataAs<IGeometry>(id);
    if(geometryPtr == nullptr)
    {
      continue;
    }
    std::array<const AttributeMatrix*, 5> elementMatrices = {};
    if(const auto* gridPtr = dynamic_cast<const IGridGeometry*>(geometryPtr); gridPtr != nullptr)
    {
      elementMatrices[0] = gridPtr->getCellData();
    }
    if(const auto* nodesPtr = dynamic_cast<const INodeGeometry0D*>(geometryPtr); nodesPtr != nullptr)
    {
      elementMatrices[1] = nodesPtr->getVertexAttributeMatrix();
    }
    if(const auto* edgesPtr = dynamic_cast<const INodeGeometry1D*>(geometryPtr); edgesPtr != nullptr)
    {
      elementMatrices[2] = edgesPtr->getEdgeAttributeMatrix();
    }
    if(const auto* facesPtr = dynamic_cast<const INodeGeometry2D*>(geometryPtr); facesPtr != nullptr)
    {
      elementMatrices[3] = facesPtr->getFaceAttributeMatrix();
    }
    if(const auto* cellsPtr = dynamic_cast<const INodeGeometry3D*>(geometryPtr); cellsPtr != nullptr)
    {
      elementMatrices[4] = cellsPtr->getPolyhedraAttributeMatrix();
    }
    for(const auto* matrixPtr : elementMatrices)
    {
      if(matrixPtr != nullptr && matrixPtr->getId() == featuresPtr->getId())
      {
        const auto geometryPaths = geometryPtr->getDataPaths();
        return MakeErrorResult(-67460, fmt::format("Geometry '{}' uses Feature Attribute Matrix '{}' for element data. Select a Feature Attribute Matrix that no geometry uses for element data.",
                                                   geometryPaths.empty() ? geometryPtr->getName() : geometryPaths.front().toString(), featureAttributeMatrixPath.toString()));
      }
    }
  }
  return {};
}

Result<> ValidateFeatureAttributeMatrixInGeometry(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& featureAttributeMatrixPath, int32 errorCode,
                                                  std::string_view sourceParameterName, const DataPath& sourceArrayPath)
{
  const auto* gridGeomPtr = dataStructure.getDataAs<IGridGeometry>(geometryPath);
  if(gridGeomPtr == nullptr || gridGeomPtr->getCellData() == nullptr)
  {
    return MakeErrorResult(errorCode, fmt::format("The Feature Attribute Matrix '{}' (the parent of **{}** '{}') requires a Cell Attribute Matrix in the selected grid geometry '{}'. "
                                                  "Select a geometry with a Cell Attribute Matrix.",
                                                  featureAttributeMatrixPath.toString(), sourceParameterName, sourceArrayPath.toString(), geometryPath.toString()));
  }
  const auto* featureAttributeMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(featureAttributeMatrixPath);
  if(featureAttributeMatrixPtr == nullptr || featureAttributeMatrixPtr->getId() == gridGeomPtr->getCellData()->getId() || !gridGeomPtr->contains(featureAttributeMatrixPtr))
  {
    return MakeErrorResult(errorCode,
                           fmt::format("The Feature Attribute Matrix '{}' (the parent of **{}** '{}') must be an Attribute Matrix directly under the selected geometry '{}' "
                                       "and must not be its Cell Attribute Matrix '{}'. Select a feature DataArray from a different Attribute Matrix directly under that geometry.",
                                       featureAttributeMatrixPath.toString(), sourceParameterName, sourceArrayPath.toString(), geometryPath.toString(), gridGeomPtr->getCellDataPath().toString()));
  }
  return {};
}

Result<> ValidateFeatureAttributeMatrixInGeometry(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& featureAttributeMatrixPath, int32 errorCode,
                                                  std::string_view parameterName)
{
  const auto* gridGeomPtr = dataStructure.getDataAs<IGridGeometry>(geometryPath);
  if(gridGeomPtr == nullptr || gridGeomPtr->getCellData() == nullptr)
  {
    return MakeErrorResult(
        errorCode, fmt::format("The Attribute Matrix '{}' selected for **{}** requires a Cell Attribute Matrix in the selected grid geometry '{}'. Select a geometry with a Cell Attribute Matrix.",
                               featureAttributeMatrixPath.toString(), parameterName, geometryPath.toString()));
  }
  const auto* featureAttributeMatrixPtr = dataStructure.getDataAs<AttributeMatrix>(featureAttributeMatrixPath);
  if(featureAttributeMatrixPtr == nullptr || featureAttributeMatrixPtr->getId() == gridGeomPtr->getCellData()->getId() || !gridGeomPtr->contains(featureAttributeMatrixPtr))
  {
    return MakeErrorResult(errorCode, fmt::format("The Attribute Matrix '{}' selected for **{}** must be a direct child of the selected geometry '{}' and must not be its Cell Attribute Matrix '{}'.",
                                                  featureAttributeMatrixPath.toString(), parameterName, geometryPath.toString(), gridGeomPtr->getCellDataPath().toString()));
  }
  return {};
}

bool CheckArraysAreSameType(const DataStructure& dataStructure, const std::vector<DataPath>& dataArrayPaths)
{
  std::set<nx::core::DataType> types;
  for(const auto& dataPath : dataArrayPaths)
  {
    const auto* dataArrayPtr = dataStructure.getDataAs<IDataArray>(dataPath);
    types.insert(dataArrayPtr->getDataType());
  }
  return types.size() == 1;
}

Result<> ConditionalReplaceValueInArray(const std::string& valueAsStr, DataObject& inputDataObject, const IDataArray& conditionalDataArray, bool invertMask)
{
  const IDataArray& iDataArray = dynamic_cast<IDataArray&>(inputDataObject);
  const nx::core::DataType arrayType = iDataArray.getDataType();
  return ExecuteDataFunction(ConditionalReplaceValueInArrayFromString{}, arrayType, valueAsStr, inputDataObject, conditionalDataArray, invertMask);
}

Result<> ResizeAndReplaceDataArray(DataStructure& dataStructure, const DataPath& dataPath, ShapeType& tupleShape, IDataAction::Mode mode)
{
  auto* inputDataArrayPtr = dataStructure.getDataAs<IDataArray>(dataPath);

  if(template_helpers::CanDynamicCast<Float32ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<float32>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<Float64ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<float64>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<Int8ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<int8>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<UInt8ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<uint8>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<Int16ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<int16>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<UInt16ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<uint16>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<Int32ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<int32>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<UInt32ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<uint32>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<Int64ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<int64>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<UInt64ArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<uint64>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }
  if(template_helpers::CanDynamicCast<BoolArrayType>()(inputDataArrayPtr))
  {
    return ReplaceArray<bool>(dataStructure, dataPath, tupleShape, mode, *inputDataArrayPtr);
  }

  return MakeErrorResult(-401, fmt::format("The input array at DataPath '{}' was of an unsupported type", dataPath.toString()));
}

namespace
{
Result<usize> ResolveFeatureCount(const DataStructure& dataStructure, const DataPath& sourceDataPath)
{
  const auto* matrixPtr = dataStructure.getDataAs<AttributeMatrix>(sourceDataPath);
  const auto* arrayPtr = dataStructure.getDataAs<IArray>(sourceDataPath);
  if(matrixPtr == nullptr && arrayPtr == nullptr)
  {
    return MakeErrorResult<usize>(TupleShapeType::k_InvalidArray, fmt::format("Select a feature Attribute Matrix or array at '{}'.", sourceDataPath.toString()));
  }
  return ResolveTupleCount(matrixPtr != nullptr ? matrixPtr->getNumberOfTuples() : arrayPtr->getNumberOfTuples(), sourceDataPath.toString());
}
} // namespace

Result<> ValidateFeatureIdsToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32ArrayType& featureIds, bool ignoreNegativeValues,
                                                            const IFilter::MessageHandler& messageHandler)
{
  return ValidateFeatureIdsToFeatureAttributeMatrixIndexing(dataStructure, sourceDataPath, featureIds, ignoreNegativeValues, messageHandler, nullptr);
}

Result<> ValidateFeatureIdsToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32ArrayType& featureIds, bool ignoreNegativeValues,
                                                            const IFilter::MessageHandler& messageHandler, const std::atomic_bool* shouldCancel)
{
  messageHandler.sendMessage(IFilter::ProgressMessageType{IFilter::ProgressMessageType::Type::Info, fmt::format("Validating range of values within input array '{}'...", featureIds.getName())});

  auto features = ResolveFeatureCount(dataStructure, sourceDataPath);
  if(features.invalid())
  {
    return ConvertResult(std::move(features));
  }
  const usize numFeatures = features.value();
  const auto& featureIdsStore = featureIds.getDataStoreRef();
  auto featureIdCount = ResolveTupleCount(featureIdsStore.getNumberOfTuples(), featureIds.getName());
  if(featureIdCount.invalid())
  {
    return ConvertResult(std::move(featureIdCount));
  }
  if(featureIdCount.value() == 0)
  {
    return {};
  }

  // Fixed-size bulk reads avoid one virtual store and cache operation per feature ID.
  const usize totalValues = featureIdsStore.getSize();
  constexpr usize k_BatchSize = 40000;
  int32 globalMin = std::numeric_limits<int32>::max();
  int32 globalMax = std::numeric_limits<int32>::lowest();
  std::vector<int32> batch(k_BatchSize);
  for(usize offset = 0; offset < totalValues; offset += k_BatchSize)
  {
    if(shouldCancel != nullptr && *shouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_BatchSize, totalValues - offset);
    auto readResult = featureIdsStore.copyIntoBuffer(offset, nonstd::span<int32>(batch.data(), count));
    if(readResult.invalid())
    {
      return readResult;
    }
    auto [batchMin, batchMax] = std::minmax_element(batch.begin(), batch.begin() + static_cast<std::ptrdiff_t>(count));
    globalMin = std::min(globalMin, *batchMin);
    globalMax = std::max(globalMax, *batchMax);
  }

  if(!ignoreNegativeValues && globalMin < 0)
  {
    return MakeErrorResult(
        -5355, fmt::format("Feature Ids array with name '{}' has negative values within the array. The most negative value encountered was '{}'. All values must be positive within the array",
                           featureIds.getName(), globalMin));
  }

  if(std::cmp_greater_equal(globalMax, numFeatures))
  {
    return MakeErrorResult(-5351, fmt::format("Feature Ids array with name '{}' has a value '{}' that would exceed the number of tuples {} in the selected Data Path: '{}'", featureIds.getName(),
                                              globalMax, numFeatures, sourceDataPath.toString()));
  }

  return {};
}

Result<> ValidateNeighborListToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32NeighborListType& neighborList,
                                                              const IFilter::MessageHandler& messageHandler, const std::atomic_bool* shouldCancel)
{
  messageHandler.sendMessage(
      IFilter::ProgressMessageType{IFilter::ProgressMessageType::Type::Info, fmt::format("Validating range of values within input NeighborList '{}'...", neighborList.getName())});

  auto features = ResolveFeatureCount(dataStructure, sourceDataPath);
  if(features.invalid())
  {
    return ConvertResult(std::move(features));
  }
  const usize numFeatures = features.value();
  auto listCount = ResolveTupleCount(neighborList.getNumberOfTuples(), neighborList.getName());
  if(listCount.invalid())
  {
    return ConvertResult(std::move(listCount));
  }
  const usize numLists = listCount.value();
  for(usize listIndex = 0; listIndex < numLists; listIndex++)
  {
    if(shouldCancel != nullptr && *shouldCancel)
    {
      return {};
    }
    for(const int32 neighbor : neighborList.at(listIndex))
    {
      if(neighbor < 0)
      {
        return MakeErrorResult(-5356,
                               fmt::format("NeighborList '{}' has the negative value {} in the list of tuple {}. Every value must be zero or greater.", neighborList.getName(), neighbor, listIndex));
      }
      if(std::cmp_greater_equal(neighbor, numFeatures))
      {
        return MakeErrorResult(-5357, fmt::format("NeighborList '{}' has the value {} in the list of tuple {} that would exceed the number of tuples {} in the selected Data Path: '{}'",
                                                  neighborList.getName(), neighbor, listIndex, numFeatures, sourceDataPath.toString()));
      }
    }
  }
  return {};
}

void InitializeNeighborList(DataStructure& dataStructure, const DataPath& neighborListPath)
{
  auto* neighborListPtr = dataStructure.getDataAs<INeighborList>(neighborListPath);
  ExecuteNeighborFunction(InitializeNeighborListFunctor{}, neighborListPtr->getDataType(), neighborListPtr);
}

//-----------------------------------------------------------------------------
bool ConvertIDataArray(const std::shared_ptr<IDataArray>& dataArray, const std::string& dataFormat)
{
  auto dataType = dataArray->getDataType();
  switch(dataType)
  {
  case DataType::int8:
    return ConvertDataArrayDataStore<int8>(std::dynamic_pointer_cast<DataArray<int8>>(dataArray), dataFormat);
  case DataType::int16:
    return ConvertDataArrayDataStore<int16>(std::dynamic_pointer_cast<DataArray<int16>>(dataArray), dataFormat);
  case DataType::int32:
    return ConvertDataArrayDataStore<int32>(std::dynamic_pointer_cast<DataArray<int32>>(dataArray), dataFormat);
  case DataType::int64:
    return ConvertDataArrayDataStore<int64>(std::dynamic_pointer_cast<DataArray<int64>>(dataArray), dataFormat);
  case DataType::uint8:
    return ConvertDataArrayDataStore<uint8>(std::dynamic_pointer_cast<DataArray<uint8>>(dataArray), dataFormat);
  case DataType::uint16:
    return ConvertDataArrayDataStore<uint16>(std::dynamic_pointer_cast<DataArray<uint16>>(dataArray), dataFormat);
  case DataType::uint32:
    return ConvertDataArrayDataStore<uint32>(std::dynamic_pointer_cast<DataArray<uint32>>(dataArray), dataFormat);
  case DataType::uint64:
    return ConvertDataArrayDataStore<uint64>(std::dynamic_pointer_cast<DataArray<uint64>>(dataArray), dataFormat);
  case DataType::boolean:
    return ConvertDataArrayDataStore<bool>(std::dynamic_pointer_cast<DataArray<bool>>(dataArray), dataFormat);
  case DataType::float32:
    return ConvertDataArrayDataStore<float32>(std::dynamic_pointer_cast<DataArray<float32>>(dataArray), dataFormat);
  case DataType::float64:
    return ConvertDataArrayDataStore<float64>(std::dynamic_pointer_cast<DataArray<float64>>(dataArray), dataFormat);
  default:
    return false;
  }
}

Result<IArray*> CreateDefaultValueArrayFromArray(DataStructure& destDataStructure, IArray* array, const std::string& newArrayName, const ShapeType& tupleShape, const std::string& defaultValue,
                                                 const std::optional<DataObject::IdType> parentId)
{
  switch(array->getArrayType())
  {
  case IArray::ArrayType::StringArray: {
    auto* newStringArrayPtr = StringArray::Create(destDataStructure, newArrayName, parentId);
    auto resizeResult = newStringArrayPtr->resizeTuples(tupleShape);
    if(resizeResult.invalid())
    {
      return ConvertInvalidResult<IArray*>(std::move(resizeResult));
    }
    // NOLINTNEXTLINE(modernize-use-ranges) simplnx array and store iterators return a proxy that the std::ranges algorithms cannot write through.
    std::fill(newStringArrayPtr->begin(), newStringArrayPtr->end(), defaultValue);
    return {newStringArrayPtr};
  }
  case IArray::ArrayType::DataArray: {
    auto* iDataArrayPtr = dynamic_cast<IDataArray*>(array);
    auto result =
        ExecuteDataFunction(CreateDefaultValueDataArrayFunctor{}, iDataArrayPtr->getDataType(), destDataStructure, newArrayName, tupleShape, array->getComponentShape(), defaultValue, parentId);
    if(result.invalid())
    {
      return MakeErrorResult<IArray*>(-1050, fmt::format("Unable to create default-initialized data array to append to data array '{}': {}", array->getName(), result.errors()[0].message));
    }
    return result;
  }
  case IArray::ArrayType::NeighborListArray: {
    auto* iNeighborListPtr = dynamic_cast<INeighborList*>(array);
    auto result = ExecuteNeighborFunction(CreateDefaultValueNeighborListFunctor{}, iNeighborListPtr->getDataType(), destDataStructure, newArrayName, tupleShape, parentId);
    if(result.invalid())
    {
      return MakeErrorResult<IArray*>(-1051, fmt::format("Unable to create default-initialized neighbor list to append to neighbor list '{}': {}", array->getName(), result.errors()[0].message));
    }
    return result;
  }
  case IArray::ArrayType::Any:
  default: {
    return MakeErrorResult<IArray*>(
        -1052, fmt::format("Unable to create a default-initialized array: array '{}' is not a StringArray, DataArray, or NeighborList, and these are the only array types supported by this filter!",
                           array->getName()));
  }
  }
}

namespace transfer_geometry_element_data
{
void TransferElementData(DataStructure& m_DataStructure, AttributeMatrix& destCellDataAM, const std::vector<DataPath>& sourceDataPaths, const std::vector<usize>& newEdgesIndexList,
                         const std::atomic_bool& m_ShouldCancel, const IFilter::MessageHandler& m_MessageHandler)
{
  // Each task owns one source and destination array pair. No two tasks access the
  // same DataArray.
  ParallelTaskAlgorithm taskRunner;
  for(const auto& edgeDataArrayPath : sourceDataPaths)
  {
    if(m_ShouldCancel)
    {
      return;
    }

    const auto& oldDataArray = m_DataStructure.getDataRefAs<IDataArray>(edgeDataArrayPath);
    const std::string srcName = oldDataArray.getName();

    auto& newDataArray = dynamic_cast<IDataArray&>(destCellDataAM.at(srcName));
    m_MessageHandler.sendInfoMessage(fmt::format("Copying Data Array {}", srcName));
    ExecuteParallelFunction<CopyCellDataArray>(oldDataArray.getDataType(), taskRunner, oldDataArray, newDataArray, newEdgesIndexList, m_ShouldCancel);
  }
  taskRunner.wait();
}

void CreateDataArrayActions(const DataStructure& dataStructure, const TupleShapeType& destinationShape, const MultiArraySelectionParameter::ValueType& selectedArrayPaths,
                            const DataPath& reducedGeometryPathAttrMatPath, Result<OutputActions>& resultOutputActions)
{
  // Preserve each source value type and component shape in the destination action.
  for(const auto& dataPath : selectedArrayPaths)
  {
    const auto& srcArray = dataStructure.getDataRefAs<IDataArray>(dataPath);
    DataType dataType = srcArray.getDataType();
    ShapeType componentShape = srcArray.getIDataStoreRef().getComponentShape();
    DataPath dataArrayPath = reducedGeometryPathAttrMatPath.createChildPath(srcArray.getName());
    resultOutputActions.value().appendAction(std::make_unique<CreateArrayAction>(dataType, destinationShape, std::move(componentShape), dataArrayPath));
  }
}

void CreateDataArrayActions(const DataStructure& dataStructure, const AttributeMatrix* sourceAttrMatPtr, const MultiArraySelectionParameter::ValueType& selectedArrayPaths,
                            const DataPath& reducedGeometryPathAttrMatPath, Result<OutputActions>& resultOutputActions)
{
  CreateDataArrayActions(dataStructure, sourceAttrMatPtr->getShape(), selectedArrayPaths, reducedGeometryPathAttrMatPath, resultOutputActions);
}
} // namespace transfer_geometry_element_data
} // namespace nx::core

// -----------------------------------------------------------------------------
Result<usize> nx::core::ComputeDimensionProduct(nonstd::span<const usize> dimensions, const std::string& name, int32 errorCode)
{
  if(std::ranges::find(dimensions, usize{0}) != dimensions.end())
  {
    return {usize{0}};
  }
  usize product = 1;
  for(const usize dimension : dimensions)
  {
    if(dimension > std::numeric_limits<usize>::max() / product)
    {
      return MakeErrorResult<usize>(errorCode, fmt::format("{} dimensions [{}] have a product that exceeds {}. Use a shape with a representable count.", name,
                                                           string_utilities::FormatDimensions(dimensions), std::numeric_limits<usize>::max()));
    }
    product *= dimension;
  }
  return {product};
}

// -----------------------------------------------------------------------------
Result<ShapeType> nx::core::ConvertDimensions(nonstd::span<const float64> dimensions, const std::string& name, ZeroDimensionPolicy zeroPolicy, LegacyDimensionCheck legacyCheck, int32 legacyErrorCode)
{
  const float64 minimum = zeroPolicy == ZeroDimensionPolicy::Allow ? 0.0 : 1.0;
  const float64 upperExclusive = std::ldexp(1.0, std::numeric_limits<usize>::digits);
  ShapeType shape;
  shape.reserve(dimensions.size());
  for(usize index = 0; index < dimensions.size(); ++index)
  {
    const float64 value = dimensions[index];
    if(!std::isfinite(value) || value < minimum || !(value < upperExclusive) || std::floor(value) != value)
    {
      const bool legacyFailure = (legacyCheck == LegacyDimensionCheck::Zero && value == 0.0) ||
                                 (legacyCheck == LegacyDimensionCheck::PositiveWhole && (!(value >= 1.0) || std::floor(value) != value)) ||
                                 (legacyCheck == LegacyDimensionCheck::NonPositive && value <= 0.0);
      std::string reason;
      if(legacyFailure && legacyCheck == LegacyDimensionCheck::Zero)
      {
        reason = "cannot be 0";
      }
      else if(legacyFailure && legacyCheck == LegacyDimensionCheck::PositiveWhole)
      {
        reason = "must be a positive whole number";
      }
      else if(!std::isfinite(value))
      {
        reason = "is not finite";
      }
      else if(value < minimum)
      {
        reason = "is below the minimum";
      }
      else if(!(value < upperExclusive))
      {
        reason = "is at or above the exclusive upper bound";
      }
      else
      {
        reason = "is not a whole number";
      }
      return MakeErrorResult<ShapeType>(legacyFailure ? legacyErrorCode : dimension_conversion::k_InvalidValue,
                                        fmt::format("{} dimension at index {} {} (value {}). Use finite whole numbers in [{}, {}).", name, index, reason, value, minimum, upperExclusive));
    }
    shape.push_back(static_cast<usize>(value));
  }
  auto product = ComputeDimensionProduct(shape, name);
  if(product.invalid())
  {
    return ConvertInvalidResult<ShapeType>(std::move(product));
  }
  return {std::move(shape)};
}

// -----------------------------------------------------------------------------
Result<ShapeType> nx::core::ConvertDimensions(const std::string& dimensions, const std::string& name, ZeroDimensionPolicy zeroPolicy, int32 parseErrorCode)
{
  const usize minimum = zeroPolicy == ZeroDimensionPolicy::Allow ? 0 : 1;
  ShapeType shape;
  usize start = 0;
  usize index = 0;
  while(true)
  {
    const usize comma = dimensions.find(',', start);
    const usize end = comma == std::string::npos ? dimensions.size() : comma;
    std::string_view token(dimensions.data() + start, end - start);
    const usize first = token.find_first_not_of(" \t\r\n\f\v");
    if(first == std::string_view::npos)
    {
      token = {};
    }
    else
    {
      token = token.substr(first, token.find_last_not_of(" \t\r\n\f\v") - first + 1);
    }
    uint64 value = 0;
    bool parsed = false;
    if(!token.empty() && token.front() >= '0' && token.front() <= '9')
    {
      const auto conversion = std::from_chars(token.data(), token.data() + token.size(), value, 10);
      parsed = conversion.ec == std::errc{} && conversion.ptr == token.data() + token.size() && value <= std::numeric_limits<usize>::max();
    }
    if(!parsed)
    {
      return MakeErrorResult<ShapeType>(parseErrorCode,
                                        fmt::format("{} dimension token '{}' at index {} is invalid. Use comma-separated unsigned decimal integers in [{}, {}], without signs or trailing characters.",
                                                    name, token, index, minimum, std::numeric_limits<usize>::max()));
    }
    if(value == 0 && zeroPolicy == ZeroDimensionPolicy::Reject)
    {
      return MakeErrorResult<ShapeType>(dimension_conversion::k_ZeroDimension, fmt::format("{} dimension token '{}' at index {} cannot be 0. Use unsigned decimal integers in [1, {}].", name, token,
                                                                                           index, std::numeric_limits<usize>::max()));
    }
    shape.push_back(static_cast<usize>(value));
    if(comma == std::string::npos)
    {
      break;
    }
    start = comma + 1;
    ++index;
  }
  auto product = ComputeDimensionProduct(shape, name);
  if(product.invalid())
  {
    return ConvertInvalidResult<ShapeType>(std::move(product));
  }
  return {std::move(shape)};
}
