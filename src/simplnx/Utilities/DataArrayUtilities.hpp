#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Bit.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/ScratchBuffer.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractListStore.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"
#include "simplnx/Utilities/StringInterpretationUtilities.hpp"

#include <fmt/core.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>
#include <utility>

/**
 * @namespace nx::core
 * @brief Contains simplnx core types and functions.
 */
namespace nx::core
{
class IGridGeometry;

/**
 * @enum ZeroDimensionPolicy
 * @brief Selects whether an explicit dimension can be zero.
 */
enum class ZeroDimensionPolicy : uint8
{
  Reject, ///< Requires dimensions of at least one.
  Allow   ///< Permits zero dimensions.
};

/**
 * @enum LegacyDimensionCheck
 * @brief Selects the predicate that uses the legacy error code for an invalid table value.
 */
enum class LegacyDimensionCheck : uint8
{
  None,          ///< Uses the standard dimension error code for every invalid value.
  Zero,          ///< Uses the legacy error code for values equal to zero.
  PositiveWhole, ///< Uses the legacy error code for NaN, values below one, or fractional values.
  NonPositive    ///< Uses the legacy error code for values less than or equal to zero.
};

namespace dimension_conversion
{
inline constexpr int32 k_InvalidValue = -79000;
inline constexpr int32 k_ProductOverflow = -79001;
inline constexpr int32 k_InvalidToken = -79002;
inline constexpr int32 k_ZeroComponents = -79003;
inline constexpr int32 k_ElementCountOverflow = -79004;
inline constexpr int32 k_SplitSumOverflow = -79005;
inline constexpr int32 k_ComponentCapacity = -79006;
inline constexpr int32 k_StringTupleOverflow = -79007;
inline constexpr int32 k_StringCapacity = -79008;
inline constexpr int32 k_ZeroDimension = -79009;
} // namespace dimension_conversion

/**
 * @brief Checks a shape product before multiplication. A zero factor gives zero in every order.
 * @param dimensions Validated integer dimensions. An empty shape has product one.
 * @param name Identifies the shape in diagnostics.
 * @param errorCode Reports an unrepresentable product.
 * @return The product, or a contextual error. No element storage is allocated.
 */
SIMPLNX_EXPORT Result<usize> ComputeDimensionProduct(nonstd::span<const usize> dimensions, const std::string& name, int32 errorCode = dimension_conversion::k_ProductOverflow);

/**
 * @brief Converts finite whole table values below 2^usize::digits without truncation.
 * @param dimensions Table row to convert. Every scalar is checked before the product.
 * @param name Identifies the dimensions in diagnostics.
 * @param zeroPolicy Selects the minimum value, zero or one.
 * @param legacyCheck Selects an existing rejection predicate whose code must be preserved.
 * @param legacyErrorCode Reports values rejected by legacyCheck.
 * @return Validated shape with a representable product, or the first scalar or product error.
 * Invalid input returns an error without a throwing numeric conversion or an element allocation.
 */
SIMPLNX_EXPORT Result<ShapeType> ConvertDimensions(nonstd::span<const float64> dimensions, const std::string& name, ZeroDimensionPolicy zeroPolicy,
                                                   LegacyDimensionCheck legacyCheck = LegacyDimensionCheck::None, int32 legacyErrorCode = dimension_conversion::k_InvalidValue);

/**
 * @brief Parses comma-separated unsigned decimal dimensions, with ASCII whitespace around tokens.
 * @param dimensions Text to parse. Empty tokens, signs and trailing characters are errors.
 * @param name Identifies the dimensions in diagnostics.
 * @param zeroPolicy Selects the minimum value, zero or one.
 * @param parseErrorCode Reports malformed or out-of-range tokens.
 * @return Validated shape with a representable product, or the first token or product error.
 * Parsing uses uint64 directly and consumes each complete token without throwing numeric conversions.
 */
SIMPLNX_EXPORT Result<ShapeType> ConvertDimensions(const std::string& dimensions, const std::string& name, ZeroDimensionPolicy zeroPolicy, int32 parseErrorCode = dimension_conversion::k_InvalidToken);

/**
 * @brief Checks that data has one tuple per geometry cell.
 * @param geometry Supplies the cell count.
 * @param geometryPath Identifies the geometry in an error message.
 * @param tupleCount Number of tuples in the selected data.
 * @param dataPath Identifies the selected data in an error message.
 * @param errorCode Error code to return if the counts differ.
 * @return Empty valid result if the counts match; otherwise, an error with both paths and counts.
 *
 * This check compares counts only. It does not read array values or require matching tuple shapes or a common parent.
 * The error omits a filter-name prefix. The selected paths identify the geometry and data.
 */
SIMPLNX_EXPORT Result<> ValidateCellTupleCount(const IGridGeometry& geometry, const DataPath& geometryPath, usize tupleCount, const DataPath& dataPath, int32 errorCode);

/** @brief Checks a known tuple count against the grid. Preflight defers only an unresolved count. */
SIMPLNX_EXPORT Result<> ValidateCellTupleCount(const IGridGeometry& geometry, const DataPath& geometryPath, TupleCountType tupleCount, const DataPath& dataPath, int32 errorCode);

/**
 * @brief Checks that each array has one tuple per geometry cell.
 * @param dataStructure Owns the geometry and arrays.
 * @param geometryPath Identifies the geometry that supplies the cell count.
 * @param dataPaths Identifies the arrays to check in order.
 * @param errorCode Error code to return if the counts differ.
 * @return Empty valid result if all counts match; otherwise, the first error with both paths and counts.
 * @pre geometryPath identifies an IGridGeometry and dataPaths identify IArray objects.
 *
 * This check compares counts only. It does not read array values or require matching tuple shapes or a common parent.
 */
SIMPLNX_EXPORT Result<> ValidateCellTupleCount(const DataStructure& dataStructure, const DataPath& geometryPath, const std::vector<DataPath>& dataPaths, int32 errorCode);

/**
 * @brief Names one selected array for ValidateSameTupleCount().
 */
struct NamedArrayPath
{
  /**
   * @brief Pairs a parameter display name with the array selected for it.
   * @param displayName Parameter display name used in the error. It must outlive this object.
   * @param arrayPath Identifies the selected array.
   */
  NamedArrayPath(std::string_view displayName, DataPath arrayPath)
  : name(displayName)
  , path(std::move(arrayPath))
  {
  }

  /// Parameter display name used in the error.
  std::string_view name;
  /// Identifies the selected array.
  DataPath path;
};

/**
 * @brief Checks that arrays read with the same index have the same tuple count.
 * @param dataStructure Owns the arrays.
 * @param arrays Names and identifies the arrays to compare, in error-reporting order.
 * @param errorCode Error code to return if the counts differ.
 * @return Valid if all known counts agree. A mismatch reports the name, path and count of every array.
 * Pending counts defer only their own comparisons. Use CompareTupleCounts to distinguish equal from undetermined.
 * A path that does not identify an IArray object also returns an error with this code.
 *
 * This check compares counts only. It does not read array values or require matching tuple shapes or a common parent.
 * Zero or one array is valid. Include an optional array, such as a mask, only when its option is on.
 */
SIMPLNX_EXPORT Result<> ValidateSameTupleCount(const DataStructure& dataStructure, const std::vector<NamedArrayPath>& arrays, int32 errorCode);

/**
 * @brief Checks that the arrays of one multiple-array selection have the same tuple count.
 * @param dataStructure Owns the arrays.
 * @param parameterName Parameter display name used for every array in the error.
 * @param arrayPaths Identifies the arrays to compare, in error-reporting order.
 * @param errorCode Error code to return if the counts differ.
 * @return Valid if all known counts agree. A mismatch reports the name, path and count of every array.
 * Pending counts defer only their own comparisons. Use CompareTupleCounts to distinguish equal from undetermined.
 * A path that does not identify an IArray object also returns an error with this code.
 */
SIMPLNX_EXPORT Result<> ValidateSameTupleCount(const DataStructure& dataStructure, std::string_view parameterName, const std::vector<DataPath>& arrayPaths, int32 errorCode);

/**
 * @brief Checks that selected data has one tuple per vertex, edge, face or cell of a node geometry.
 * @pre The geometry and array selections are valid. elementList and elementMatrixPtr describe the same elements.
 * @param dataStructure Resolves the selected array.
 * @param geometryPath Selected node geometry.
 * @param elementList Vertex or connectivity list for the elements being indexed.
 * @param elementMatrixPtr Associated Attribute Matrix, or nullptr if none is assigned.
 * @param arrayPath Selected element data, which may be outside the geometry.
 * @param errorCode Error code to return for a mismatch.
 * @return An error if any known counts differ. Execution must resolve pending inputs before indexing them.
 */
SIMPLNX_EXPORT Result<> ValidateMeshTupleCount(const DataStructure& dataStructure, const DataPath& geometryPath, const IDataArray& elementList, const AttributeMatrix* elementMatrixPtr,
                                               const DataPath& arrayPath, int32 errorCode);

/**
 * @brief Checks selected arrays against each other and all known counts for one mesh element type.
 * @pre Geometry and array selections are valid. The list and optional matrix describe the same elements.
 * @param dataStructure Resolves the selected arrays.
 * @param geometryPath Selected node geometry.
 * @param elementList Vertex or connectivity list indexed by the filter.
 * @param elementMatrixPtr Associated Attribute Matrix, or nullptr if none is assigned.
 * @param arrayPaths Arrays indexed by the same elements, including any active mask.
 * @param errorCode Error code to return when known counts disagree.
 * @return The first mismatch. An unresolved count never masks a known conflict.
 */
SIMPLNX_EXPORT Result<> ValidateMeshTupleCounts(const DataStructure& dataStructure, const DataPath& geometryPath, const IDataArray& elementList, const AttributeMatrix* elementMatrixPtr,
                                                nonstd::span<const DataPath> arrayPaths, int32 errorCode);

/**
 * @brief Tests whether a path's parent identifies the specified Attribute Matrix.
 * @param dataStructure Resolves path identifiers.
 * @param arrayPath Candidate child path.
 * @param attributeMatrix Attribute Matrix whose ID the parent must match.
 * @return True when parent IDs match; false when the parent is absent or the path has fewer than two components.
 *
 * The function supports multiple parent paths of the same Attribute Matrix.
 * It does not check whether the leaf exists or is a DataArray.
 */
SIMPLNX_EXPORT bool IsChildOfAttributeMatrix(const DataStructure& dataStructure, const DataPath& arrayPath, const AttributeMatrix& attributeMatrix);

/**
 * @brief Validates that an array belongs to a grid geometry's Cell Attribute Matrix.
 * @param dataStructure Resolves the selected objects.
 * @param geometryPath Identifies the grid geometry.
 * @param arrayPath Identifies the DataArray to validate.
 * @param errorCode Error code to return for an invalid location or missing Cell Attribute Matrix.
 * @param parameterName Parameter display name used in the error.
 * @return Success for a direct child of the Cell Attribute Matrix, or an error.
 * @note Checks parent membership only. The caller must validate that each selected leaf exists and is a DataArray.
 */
SIMPLNX_EXPORT Result<> ValidateArrayInGeometryCellData(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& arrayPath, int32 errorCode, std::string_view parameterName);

/**
 * @brief Validates ignored arrays against a grid geometry's Cell Attribute Matrix.
 * @param dataStructure Resolves the selected objects.
 * @param geometryPath Identifies the grid geometry.
 * @param arrayPaths Identifies the DataArrays to validate, in error-reporting order.
 * @param errorCode Error code to return for an invalid location or missing Cell Attribute Matrix.
 * @param parameterName Parameter display name used in the error.
 * @return Error for the first invalid path or missing Cell Attribute Matrix; otherwise success.
 * @note Checks parent membership only. The caller must validate that each selected leaf exists and is a DataArray.
 */
SIMPLNX_EXPORT Result<> ValidateArraysInGeometryCellData(const DataStructure& dataStructure, const DataPath& geometryPath, const std::vector<DataPath>& arrayPaths, int32 errorCode,
                                                         std::string_view parameterName);

/**
 * @brief Maps an array path onto the geometry's Cell Attribute Matrix path.
 * @param cellDataPath Cell Attribute Matrix path returned by the geometry.
 * @param arrayPath Array path whose target name is preserved.
 * @return Child path under cellDataPath with the array's target name.
 *
 * The Cell Attribute Matrix can have more than one DataPath. Algorithms compare DataPaths with ==
 * and find sibling Cell arrays through FeatureIdsArrayPath.getParent(). Feature Ids and ignored arrays
 * must therefore use the geometry's Cell Attribute Matrix path. This function does not validate array membership.
 */
SIMPLNX_EXPORT DataPath MapToGeometryCellDataPath(const DataPath& cellDataPath, const DataPath& arrayPath);

/**
 * @brief Maps array paths onto the geometry's Cell Attribute Matrix path.
 * @param cellDataPath Cell Attribute Matrix path returned by the geometry.
 * @param arrayPaths Array paths whose target names and order are preserved.
 * @return Child paths under cellDataPath with the arrays' target names, in input order.
 *
 * The Cell Attribute Matrix can have more than one DataPath. Algorithms compare DataPaths with ==
 * and find sibling Cell arrays through FeatureIdsArrayPath.getParent(). Feature Ids and ignored arrays
 * must therefore use the geometry's Cell Attribute Matrix path. This function does not validate array membership.
 */
SIMPLNX_EXPORT std::vector<DataPath> MapToGeometryCellDataPath(const DataPath& cellDataPath, const std::vector<DataPath>& arrayPaths);

/**
 * @brief Rejects a Feature Attribute Matrix registered as element data by any geometry, including linked matrices.
 * @param dataStructure Supplies every geometry to check by object identity.
 * @param featureAttributeMatrixPath Identifies the selected Feature Attribute Matrix.
 * @return Error -67460 if any geometry uses the matrix for element data. Otherwise, a valid result.
 * @pre featureAttributeMatrixPath resolves to an AttributeMatrix.
 */
[[nodiscard]] SIMPLNX_EXPORT Result<> ValidateFeatureAttributeMatrixNotElementData(const DataStructure& dataStructure, const DataPath& featureAttributeMatrixPath);

/**
 * @brief Validates a Feature Attribute Matrix directly under the selected grid geometry.
 * @param dataStructure Resolves the selected objects.
 * @param geometryPath Identifies the grid geometry.
 * @param featureAttributeMatrixPath Identifies the Feature Attribute Matrix to validate.
 * @param errorCode Error code to return for an invalid location or missing Cell Attribute Matrix.
 * @param sourceParameterName Display name of the parameter that selects the source array.
 * @param sourceArrayPath Identifies the array whose parent supplies the Feature Attribute Matrix.
 * @return Success for a direct child Attribute Matrix other than Cell Data, or an error.
 */
SIMPLNX_EXPORT Result<> ValidateFeatureAttributeMatrixInGeometry(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& featureAttributeMatrixPath, int32 errorCode,
                                                                 std::string_view sourceParameterName, const DataPath& sourceArrayPath);

/**
 * @brief Validates a directly selected Feature Attribute Matrix under the selected grid geometry.
 * @param dataStructure Resolves the selected objects.
 * @param geometryPath Identifies the grid geometry.
 * @param featureAttributeMatrixPath Identifies the selected Feature Attribute Matrix.
 * @param errorCode Error code to return for an invalid location or missing Cell Attribute Matrix.
 * @param parameterName Display name of the parameter that selects the Attribute Matrix.
 * @return Success for a direct child Attribute Matrix other than Cell Data, or an error.
 */
SIMPLNX_EXPORT Result<> ValidateFeatureAttributeMatrixInGeometry(const DataStructure& dataStructure, const DataPath& geometryPath, const DataPath& featureAttributeMatrixPath, int32 errorCode,
                                                                 std::string_view parameterName);

/**
 * @brief Replaces tuples selected by a mask.
 * @tparam T Input array value type.
 * @tparam ConditionalType Mask array value type.
 * @param inputArrayPtr Array to modify.
 * @param condArrayPtr Mask array.
 * @param replaceValue Value stored in selected tuples.
 * @param invertMask True to select false mask values.
 * @pre condArrayPtr is not null and has one tuple for each input tuple.
 */
template <class T, typename ConditionalType>
void ReplaceValue(DataArray<T>& inputArrayPtr, const DataArray<ConditionalType>* condArrayPtr, T replaceValue, bool invertMask = false)
{
  usize numTuples = RequireTupleCount(inputArrayPtr.getNumberOfTuples());

  const DataArray<ConditionalType>& conditionalArray = *condArrayPtr;
  if(invertMask)
  {
    for(usize tupleIndex = 0; tupleIndex < numTuples; tupleIndex++)
    {
      if(!conditionalArray[tupleIndex])
      {
        inputArrayPtr.initializeTuple(tupleIndex, replaceValue);
      }
    }
  }
  else
  {
    for(usize tupleIndex = 0; tupleIndex < numTuples; tupleIndex++)
    {
      if(conditionalArray[tupleIndex])
      {
        inputArrayPtr.initializeTuple(tupleIndex, replaceValue);
      }
    }
  }
}

/**
 * @struct ConditionalReplaceValueInArrayFromString
 * @brief Replaces selected array values from parsed text.
 */
struct ConditionalReplaceValueInArrayFromString
{
  /**
   * @brief Parses and replaces selected array values.
   * @tparam T Input array value type.
   * @param valueAsStr Text that supplies the replacement value.
   * @param inputDataObject Array to modify.
   * @param conditionalDataArray Mask array.
   * @param invertMask True to select false mask values.
   * @return Error if parsing or mask type validation fails.
   * @throws std::bad_cast If inputDataObject is not DataArray<T>.
   */
  template <class T>
  Result<> operator()(const std::string& valueAsStr, DataObject& inputDataObject, const IDataArray& conditionalDataArray, const bool invertMask = false)
  {
    using DataArrayType = DataArray<T>;

    auto& inputDataArray = dynamic_cast<DataArrayType&>(inputDataObject);
    Result<T> conversionResult = string_interpretation_utilities::Convert<T>(valueAsStr);
    if(conversionResult.invalid())
    {
      return MakeErrorResult<>(-4000, "Input String Value could not be converted to the appropriate numeric type.");
    }

    const nx::core::DataType arrayType = conditionalDataArray.getDataType();

    if(nx::core::DataType::uint8 == arrayType)
    {
      ReplaceValue<T, uint8>(inputDataArray, dynamic_cast<const UInt8ArrayType*>(&conditionalDataArray), conversionResult.value(), invertMask);
    }
    else if(nx::core::DataType::int8 == arrayType)
    {
      ReplaceValue<T, int8>(inputDataArray, dynamic_cast<const Int8ArrayType*>(&conditionalDataArray), conversionResult.value(), invertMask);
    }
    else if(nx::core::DataType::boolean == arrayType)
    {
      ReplaceValue<T, bool>(inputDataArray, dynamic_cast<const BoolArrayType*>(&conditionalDataArray), conversionResult.value(), invertMask);
    }
    else
    {
      return MakeErrorResult<>(-4001, "Mask array was not of type [BOOL | UINT8 | INT8].");
    }
    return {};
  }
};

/**
 * @brief Replaces selected array values from parsed text.
 * @param valueAsStr Text that supplies the replacement value.
 * @param inputDataObject Array to modify.
 * @param conditionalDataArray Mask array.
 * @param invertmask True to select false mask values.
 * @return Error if parsing or mask type validation fails.
 * @throws std::bad_cast If inputDataObject is not IDataArray.
 */
SIMPLNX_EXPORT Result<> ConditionalReplaceValueInArray(const std::string& valueAsStr, DataObject& inputDataObject, const IDataArray& conditionalDataArray, bool invertmask = false);

/**
 * @brief Converts an array to a selected storage format.
 * @tparam T Array value type.
 * @param dataArray Array whose store is replaced.
 * @param dataFormat Target storage format.
 * @return True if conversion succeeds.
 */
template <typename T>
bool ConvertDataArrayDataStore(const std::shared_ptr<DataArray<T>>& dataArray, const std::string& dataFormat)
{
  if(dataArray == nullptr)
  {
    return false;
  }
  const AbstractDataStore<T>& dataStore = dataArray->getDataStoreRef();
  auto convertedDataStore = data_store_utilities::ConvertDataStore<T>(dataStore, dataFormat);
  if(convertedDataStore == nullptr)
  {
    return false;
  }

  return dataArray->setDataStore(convertedDataStore).valid();
}

/**
 * @brief Converts an untyped array to a selected storage format.
 * @param dataArray Array whose store is replaced.
 * @param dataFormat Target storage format.
 * @return True if conversion succeeds.
 * @pre dataArray is not null.
 */
SIMPLNX_EXPORT bool ConvertIDataArray(const std::shared_ptr<IDataArray>& dataArray, const std::string& dataFormat);

/**
 * @brief Creates a NeighborList with resolver-selected storage.
 * @tparam T Neighbor-list value type.
 * @param dataStructure Data structure that owns the list.
 * @param tupleShape Tuple dimensions.
 * @param path Destination list path.
 * @param mode Preflight or execute mode.
 * @param dataFormat Explicit storage format, or empty for resolver selection.
 * @return Error if parent lookup or list creation fails.
 * @pre path has at least one segment.
 *
 * The data structure owns the created NeighborList.
 */
template <class T>
Result<> CreateNeighbors(DataStructure& dataStructure, const ShapeType& tupleShape, const DataPath& path, IDataAction::Mode mode, const std::string& dataFormat = "")
{
  static constexpr StringLiteralType k_Prefix = "CreateNeighborListAction: ";
  auto parentPath = path.getParent();

  std::optional<DataObject::IdType> dataObjectId;

  if(parentPath.getLength() != 0)
  {
    auto* parentObjectPtr = dataStructure.getData(parentPath);
    if(parentObjectPtr == nullptr)
    {
      return MakeErrorResult(-5801, fmt::format("{}Parent object \"{}\" does not exist", k_Prefix, parentPath.toString()));
    }

    dataObjectId = parentObjectPtr->getId();
  }

  const usize last = path.getLength() - 1;

  const std::string& name = path[last];
  // The resolver selects the backing storage.
  auto listStore = data_store_utilities::CreateListStore<T>(dataStructure, path, tupleShape, mode, dataFormat);
  NeighborList<T>* neighborListPtr = NeighborList<T>::Create(dataStructure, name, listStore, dataObjectId);

  if(neighborListPtr == nullptr)
  {
    return MakeErrorResult(-5802, fmt::format("{}Unable to create NeighborList at \"{}\"", k_Prefix, path.toString()));
  }

  return {};
}

/**
 * @brief Returns a typed array at a data path.
 * @tparam T Array value type.
 * @param dataStructure Data structure to search.
 * @param path Array path.
 * @return Reference to a DataArray<T> owned by dataStructure.
 * @throws std::runtime_error If path does not identify DataArray<T>.
 */
template <class T>
DataArray<T>& ArrayRefFromPath(DataStructure& dataStructure, const DataPath& path)
{
  DataObject* objectPtr = dataStructure.getData(path);
  auto* dataArrayPtr = dynamic_cast<DataArray<T>*>(objectPtr);
  if(dataArrayPtr == nullptr)
  {
    throw std::runtime_error("Can't obtain DataArray");
  }
  return *dataArrayPtr;
}

namespace detail
{
inline int FileSeek64(std::FILE* filePtr, int64 offset, int origin)
{
#if defined(_MSC_VER)
  return _fseeki64(filePtr, offset, origin);
#else
  return std::fseek(filePtr, static_cast<long>(offset), origin);
#endif
}
} // namespace detail

/**
 * @brief Reads a binary file into a preallocated array in bounded pages.
 *
 * Each page is optionally byte-swapped locally and committed with
 * copyFromBuffer(), so disk-backed destinations do not incur one write per value.
 * @tparam T Binary element type.
 * @param binaryFilePath Input file path.
 * @param outputDataArray Destination array.
 * @param startByte Byte offset in the input file.
 * @param defaultBufferSize Maximum elements in one page.
 * @param swapEndian True to byte-swap each page before storage.
 * @return Error if opening, seeking, reading, or storage fails.
 */
template <typename T>
Result<> ImportFromBinaryFile(const std::filesystem::path& binaryFilePath, DataArray<T>& outputDataArray, usize startByte = 0, usize defaultBufferSize = 1000000, bool swapEndian = false)
{
  FILE* inputFilePtr = std::fopen(binaryFilePath.string().c_str(), "rb");
  if(inputFilePtr == nullptr)
  {
    return MakeErrorResult(-1000, fmt::format("Unable to open the specified file. '{}'", binaryFilePath.string()));
  }

  if(startByte > 0)
  {
    int result = detail::FileSeek64(inputFilePtr, static_cast<int64>(startByte), SEEK_SET);
    if(result != 0)
    {
      std::fclose(inputFilePtr);
      return MakeErrorResult(-1002, fmt::format("Failed to seek to byte offset {} in file '{}'", startByte, binaryFilePath.string()));
    }
  }

  const usize numElements = outputDataArray.getSize();
  if(numElements == 0)
  {
    std::fclose(inputFilePtr);
    return {};
  }
  if(defaultBufferSize == 0)
  {
    std::fclose(inputFilePtr);
    return MakeErrorResult(-1002, "The binary import buffer size must be greater than zero.");
  }
  usize chunkSize = std::min(numElements, defaultBufferSize);
  auto buffer = std::make_unique<T[]>(chunkSize);

  usize elementCounter = 0;
  while(elementCounter < numElements)
  {
    usize elementsRead = std::fread(buffer.get(), sizeof(T), chunkSize, inputFilePtr);

    // chunkSize never exceeds the elements left, so a short read is an end of file or a read error.
    if(elementsRead != chunkSize)
    {
      std::fclose(inputFilePtr);
      return MakeErrorResult(-1001, fmt::format("Unexpected end of file or read error after reading {} of {} elements from '{}'", elementCounter + elementsRead, numElements, binaryFilePath.string()));
    }

    if(swapEndian)
    {
      std::transform(buffer.get(), buffer.get() + elementsRead, buffer.get(), [](T value) { return nx::core::Byteswap(value); });
    }

    Result<> copyResult = outputDataArray.getDataStoreRef().copyFromBuffer(elementCounter, nonstd::span<const T>(buffer.get(), elementsRead));
    if(copyResult.invalid())
    {
      std::fclose(inputFilePtr);
      return copyResult;
    }

    elementCounter += elementsRead;

    usize elementsLeft = numElements - elementCounter;

    chunkSize = std::min(elementsLeft, chunkSize);
  }

  std::fclose(inputFilePtr);

  return {};
}

/**
 * @brief Imports a binary file into an in-memory array.
 * @tparam T Binary element type.
 * @param filename Input file path.
 * @param name Array name.
 * @param dataStructure Data structure that owns the array.
 * @param tupleShape Tuple dimensions.
 * @param componentShape Component dimensions.
 * @param parentId Parent object identifier.
 * @return Array owned by dataStructure, or nullptr if validation or import fails.
 * @throws std::filesystem::filesystem_error If file status or size cannot be read.
 */
template <typename T>
DataArray<T>* ImportFromBinaryFile(const std::string& filename, const std::string& name, DataStructure& dataStructure, const ShapeType& tupleShape, const ShapeType& componentShape,
                                   DataObject::IdType parentId = {})
{
  // std::cout << "  Reading file " << filename << std::endl;
  using DataStoreType = DataStore<T>;
  using ArrayType = DataArray<T>;

  if(!std::filesystem::exists(filename))
  {
    std::cout << "File Does Not Exist:'" << filename << "'\n";
    return nullptr;
  }

  std::shared_ptr<DataStoreType> dataStore = std::shared_ptr<DataStoreType>(new DataStoreType({tupleShape}, componentShape, static_cast<T>(0)));
  ArrayType* dataArrayPtr = ArrayType::Create(dataStructure, name, dataStore, parentId);

  const usize fileSize = std::filesystem::file_size(filename);
  const usize numBytesToRead = dataArrayPtr->getSize() * sizeof(T);
  if(numBytesToRead != fileSize)
  {
    std::cout << "FileSize '" << fileSize << "' and Allocated Size '" << numBytesToRead << "' do not match\n";
    return nullptr;
  }

  Result<> result = ImportFromBinaryFile(std::filesystem::path(filename), *dataArrayPtr);
  if(result.invalid())
  {
    return nullptr;
  }

  return dataArrayPtr;
}

/**
 * @brief Replaces a destination object with an array deep copy.
 * @tparam ArrayType Supported array type.
 * @param dataStructure Data structure that owns both paths.
 * @param sourceDataPath Source array path.
 * @param destDataPath Destination array path.
 * @return Error if destination removal fails.
 * @throws std::out_of_range If sourceDataPath does not exist.
 * @throws std::bad_cast If sourceDataPath does not identify ArrayType.
 */
template <typename ArrayType>
Result<> DeepCopy(DataStructure& dataStructure, const DataPath& sourceDataPath, const DataPath& destDataPath)
{
  ArrayType& iDataArray = dataStructure.getDataRefAs<ArrayType>(sourceDataPath);
  if(dataStructure.removeData(destDataPath))
  {
    iDataArray.deepCopy(destDataPath, DataObject::CopyMode::Full);
  }
  else
  {
    return MakeErrorResult(-34600, fmt::format("Could not remove data array at path '{}' which would be replaced through a deep copy.", destDataPath.toString()));
  }
  return {};
}

/**
 * @brief Resizes and replaces an array.
 * @param dataStructure Data structure that owns the array.
 * @param dataPath Target array path.
 * @param tupleShape New tuple dimensions.
 * @param mode Preflight or execute mode.
 * @return Error if replacement fails.
 *
 * The function removes the original before it creates the replacement. A
 * creation failure leaves dataPath absent.
 */
SIMPLNX_EXPORT Result<> ResizeAndReplaceDataArray(DataStructure& dataStructure, const DataPath& dataPath, ShapeType& tupleShape, IDataAction::Mode mode);

/**
 * @brief Checks whether arrays have the same data type.
 * @param dataStructure Data structure that owns the arrays.
 * @param dataArrayPaths Array paths to compare.
 * @return True when all arrays have the same type.
 * @pre dataArrayPaths identify IDataArray objects.
 */
SIMPLNX_EXPORT bool CheckArraysAreSameType(const DataStructure& dataStructure, const std::vector<DataPath>& dataArrayPaths);

/**
 * @brief Validates feature identifiers against a source array.
 * @param dataStructure Data structure that owns the source.
 * @param sourceDataPath AttributeMatrix or array indexed by featureIds.
 * @param featureIds Feature identifier array.
 * @param ignoreNegativeValues True to ignore negative identifiers.
 * @param messageHandler Receives validation progress.
 * @return Error for a disallowed negative identifier, an out-of-range nonnegative identifier, or a failed read.
 */
SIMPLNX_EXPORT Result<> ValidateFeatureIdsToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32ArrayType& featureIds,
                                                                           bool ignoreNegativeValues, const IFilter::MessageHandler& messageHandler);
/**
 * @brief Validates feature identifiers with cancellation.
 * @param dataStructure Data structure that owns the source.
 * @param sourceDataPath AttributeMatrix or array indexed by featureIds.
 * @param featureIds Feature identifier array.
 * @param ignoreNegativeValues True to ignore negative identifiers.
 * @param messageHandler Receives validation progress.
 * @param shouldCancel Optional cancellation flag.
 * @return Error for invalid identifiers or source reads.
 *
 * The routine checks cancellation between bounded batches and does not modify output.
 * Cancellation returns a valid result without completing validation.
 */
SIMPLNX_EXPORT Result<> ValidateFeatureIdsToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32ArrayType& featureIds,
                                                                           bool ignoreNegativeValues, const IFilter::MessageHandler& messageHandler, const std::atomic_bool* shouldCancel);

/**
 * @brief Validates the entries of a NeighborList of feature identifiers against a source array.
 * @param dataStructure Data structure that owns the source.
 * @param sourceDataPath AttributeMatrix or array indexed by the entries of neighborList.
 * @param neighborList NeighborList whose entries are feature identifiers.
 * @param messageHandler Receives validation progress.
 * @param shouldCancel Optional cancellation flag.
 * @return Error for a negative entry or for an entry that is not a tuple of the source.
 *
 * The routine checks cancellation between lists and does not modify output.
 * Cancellation returns a valid result without completing validation.
 */
SIMPLNX_EXPORT Result<> ValidateNeighborListToFeatureAttributeMatrixIndexing(const DataStructure& dataStructure, const DataPath& sourceDataPath, const Int32NeighborListType& neighborList,
                                                                             const IFilter::MessageHandler& messageHandler, const std::atomic_bool* shouldCancel);

/**
 * @brief Ensures NeighborList storage reaches its declared tuple count.
 * @param dataStructure Data structure that owns the list.
 * @param neighborListPath NeighborList path.
 * @pre neighborListPath identifies a nonempty INeighborList object.
 *
 * The function sets the final tuple to an empty list. NeighborList::setList()
 * grows missing preceding tuple slots through the list-store resize operation.
 */
SIMPLNX_EXPORT void InitializeNeighborList(DataStructure& dataStructure, const DataPath& neighborListPath);

/**
 * @class CopyTupleUsingIndexList
 * @brief Copies or initializes tuples from a destination-to-source map.
 * @tparam T Array value type.
 */
template <typename T>
class CopyTupleUsingIndexList
{
public:
  /**
   * @brief Creates a tuple remapper.
   * @param oldCellArray Source array.
   * @param newCellArray Destination array.
   * @param newIndices Destination-to-source tuple map.
   * @pre Referenced arrays and newIndices storage outlive this remapper.
   */
  CopyTupleUsingIndexList(const IDataArray& oldCellArray, IDataArray& newCellArray, nonstd::span<const int64> newIndices)
  : m_OldCellArray(oldCellArray)
  , m_NewCellArray(newCellArray)
  , m_NewToOldIndices(newIndices)
  {
  }
  /**
   * @brief Destroys the tuple remapper.
   */
  ~CopyTupleUsingIndexList() = default;

  /**
   * @brief Copies the tuple remapper.
   * @param other Tuple remapper to copy.
   */
  CopyTupleUsingIndexList(const CopyTupleUsingIndexList& other) = default;

  /**
   * @brief Moves the tuple remapper.
   * @param other Tuple remapper to move.
   */
  CopyTupleUsingIndexList(CopyTupleUsingIndexList&& other) noexcept = default;
  CopyTupleUsingIndexList& operator=(const CopyTupleUsingIndexList&) = delete;
  CopyTupleUsingIndexList& operator=(CopyTupleUsingIndexList&&) noexcept = delete;

  /**
   * @brief Copies a range of mapped destination tuples.
   * @param start First destination tuple index.
   * @param end One past the last destination tuple index.
   * @return Error from the first tuple copy that fails.
   */
  [[nodiscard]] Result<> convert(usize start, usize end) const
  {
    const auto& oldDataStore = m_OldCellArray.template getIDataStoreRefAs<AbstractDataStore<T>>();
    auto& newDataStore = m_NewCellArray.template getIDataStoreRefAs<AbstractDataStore<T>>();

    for(usize i = start; i < end; i++)
    {
      int64 oldIndexI = m_NewToOldIndices[i];
      if(oldIndexI >= 0)
      {
        auto copyResult = newDataStore.copyFrom(i, oldDataStore, oldIndexI, 1);
        if(copyResult.invalid())
        {
          return copyResult;
        }
      }
      else
      {
        newDataStore.fillTuple(i, 0);
      }
    }
    return {};
  }

  /**
   * @brief Copies every mapped destination tuple.
   * @return Error from the first tuple copy that fails.
   */
  [[nodiscard]] Result<> operator()() const
  {
    return convert(0, m_NewToOldIndices.size());
  }

private:
  const IDataArray& m_OldCellArray;
  IDataArray& m_NewCellArray;
  nonstd::span<const int64> m_NewToOldIndices;
};

/**
 * @namespace Indexing
 * @brief Contains multidimensional index utilities.
 */
namespace indexing
{
/**
 * @brief Flattens a position with the rightmost dimension fastest.
 * @param position Multidimensional position.
 * @param shape Dimensions of the indexed array.
 * @return Flat array index.
 * @throws std::runtime_error If position and shape dimensions differ.
 */
inline usize Flatten(const std::vector<usize>& position, const std::vector<usize>& shape)
{
  using index_type = usize;
  const usize dimensions = position.size();

  if(shape.size() != dimensions)
  {
    throw std::runtime_error("Could not flatten position due to mismatched dimensions");
  }

  index_type index = 0;
  index_type mult = 1;
  const bool usingColumnMajor = true;
  for(index_type i = 0; i < dimensions; i++)
  {
    const index_type offset = (usingColumnMajor) ? dimensions - i - 1 : i;
    index += position[offset] * mult;
    mult *= shape[offset];
  }

  return index;
}

/**
 * @brief Finds a position from a flat index with the rightmost dimension fastest.
 * @param index Flat array index.
 * @param shape Dimensions of the indexed array.
 * @return Multidimensional position.
 */
inline std::vector<uint64> FindPosition(uint64 index, const std::vector<uint64>& shape)
{
  using index_type = uint64;
  using PositionType = std::vector<index_type>;

  const bool usingColumnMajor = true;
  const usize dimensions = shape.size();
  PositionType position(dimensions);
  for(index_type i = 0; i < dimensions; i++)
  {
    const index_type offset = (usingColumnMajor) ? dimensions - i - 1 : i;
    position[offset] = index % shape[offset];
    index /= shape[offset];
  }
  return position;
}

/**
 * @brief Advances a multidimensional index.
 * @param idx Index to advance.
 * @param extent Exclusive extent of each dimension.
 */
inline void IncrementLikeOdometer(std::vector<usize>& idx, const std::vector<usize>& extent)
{
  // Carry proceeds from the fastest dimension to the slowest dimension.
  for(usize d = idx.size(); d > 0;)
  {
    --d;
    ++idx[d];

    if(idx[d] < extent[d])
    {
      break;
    }

    idx[d] = 0;
  }
}
} // namespace indexing

/**
 * @brief Creates an initialized array that matches another array type.
 * @param destDataStructure Data structure that owns the new array.
 * @param array Source array that supplies type and component shape.
 * @param newArrayName New array name.
 * @param tupleShape New tuple dimensions.
 * @param defaultValue Text that supplies the initial value.
 * @param parentId Optional parent object identifier.
 * @return Array owned by destDataStructure, or an error if conversion or creation fails.
 * @pre array is not null.
 */
SIMPLNX_EXPORT Result<IArray*> CreateDefaultValueArrayFromArray(DataStructure& destDataStructure, IArray* array, const std::string& newArrayName, const ShapeType& tupleShape,
                                                                const std::string& defaultValue, std::optional<DataObject::IdType> parentId = {});

/**
 * @brief Computes minimum and maximum values for each component.
 * @tparam T Array value type.
 * @param dataArray Array to inspect.
 * @return Minimum and maximum values for each component, or {{0, 0}} when dataArray is null.
 */
template <typename T>
std::vector<std::array<T, 2>> GetComponentMinMax(std::shared_ptr<DataArray<T>> dataArray)
{
  if(dataArray == nullptr)
  {
    return {{0, 0}};
  }
  const usize numTuples = RequireTupleCount(dataArray->getNumberOfTuples());
  const usize numComps = dataArray->getNumberOfComponents();
  std::vector<std::array<T, 2>> componentRanges(numComps, std::array<T, 2>{std::numeric_limits<T>::max(), std::numeric_limits<T>::lowest()});
  for(int i = 0; i < numTuples; ++i)
  {
    for(int j = 0; j < numComps; ++j)
    {
      const auto value = dataArray->getValue(i * numComps + j);
      if(value > componentRanges[j][1])
      {
        componentRanges[j][1] = value;
      }
      if(value < componentRanges[j][0])
      {
        componentRanges[j][0] = value;
      }
    }
  }
  return componentRanges;
}

/**
 * @namespace CopyFromArray
 * @brief Contains storage-aware array copy and append utilities.
 */
namespace copy_from_array
{
/**
 * @class ParallelTaskResult
 * @brief Stores the first invalid result from parallel array tasks.
 *
 * Tasks stop after the first reported error. The state retains warnings that completed before that error.
 */
class SIMPLNX_EXPORT ParallelTaskResult
{
public:
  /**
   * @brief Tests whether a task reported an error.
   * @return True if pending tasks must stop.
   */
  bool shouldAbort() const noexcept
  {
    return m_ShouldAbort.load();
  }

  /**
   * @brief Stores task warnings or the first task error.
   * @param result Supplies one completed task result.
   */
  void store(Result<> result)
  {
    const std::lock_guard<std::mutex> lock(m_Mutex);
    if(m_Result.invalid())
    {
      return;
    }
    if(result.invalid())
    {
      m_ShouldAbort = true;
    }
    m_Result = MergeResults(std::move(m_Result), std::move(result));
  }

  /**
   * @brief Moves the stored result after all tasks join.
   * @return The first error and warnings that completed before that error.
   * @pre The associated task runner has completed all tasks.
   */
  [[nodiscard]] Result<> takeResult()
  {
    const std::lock_guard<std::mutex> lock(m_Mutex);
    return std::move(m_Result);
  }

private:
  std::atomic_bool m_ShouldAbort = false;
  std::mutex m_Mutex;
  Result<> m_Result;
};

/**
 * @brief Appends array values at a flat destination offset.
 * @tparam K Array type.
 * @param inputArray Source array.
 * @param destArray Destination array.
 * @param offset First destination value offset.
 * @return Error from the first bulk store operation that fails.
 *
 * Numeric DataArrays use bounded bulk pages. Variable-length arrays retain
 * element-wise access because a fixed page cannot represent their tuples.
 */
template <class K>
[[nodiscard]] Result<> AppendData(const K& inputArray, K& destArray, usize offset)
{
  const usize numElements = RequireTupleCount(inputArray.getNumberOfTuples()) * inputArray.getNumberOfComponents();
  if constexpr(requires { inputArray.getDataStoreRef(); })
  {
    using ValueType = typename std::remove_reference_t<decltype(inputArray.getDataStoreRef())>::value_type;
    constexpr usize k_ChunkSize = 65536;
    // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized I/O buffer; std::array cannot represent this extent.
    auto buffer = std::make_unique<ValueType[]>(std::min(numElements, k_ChunkSize));
    const auto& srcStore = inputArray.getDataStoreRef();
    auto& dstStore = destArray.getDataStoreRef();
    for(usize i = 0; i < numElements; i += k_ChunkSize)
    {
      usize count = std::min(k_ChunkSize, numElements - i);
      auto readResult = srcStore.copyIntoBuffer(i, nonstd::span<ValueType>(buffer.get(), count));
      if(readResult.invalid())
      {
        return readResult;
      }
      auto writeResult = dstStore.copyFromBuffer(offset + i, nonstd::span<const ValueType>(buffer.get(), count));
      if(writeResult.invalid())
      {
        return writeResult;
      }
    }
  }
  else
  {
    for(usize i = 0; i < numElements; ++i)
    {
      destArray.setValue(offset + i, inputArray.at(i));
    }
  }
  return {};
}

/**
 * @brief Copies a tuple range between arrays with the same component count.
 * @tparam K Array type.
 * @param inputArray Source array.
 * @param destArray Destination array.
 * @param destTupleOffset First destination tuple.
 * @param srcTupleOffset First source tuple.
 * @param totalSrcTuples Tuple count to copy.
 * @return Error if the destination range or component count is not valid.
 * @pre The source tuple range is valid.
 *
 * Buffered copies use a fixed 65,536-element buffer. Overlapping ranges in
 * the same store are copied backward when the destination follows the source.
 */
template <class K>
[[nodiscard]] Result<> CopyData(const K& inputArray, K& destArray, usize destTupleOffset, usize srcTupleOffset, usize totalSrcTuples)
{
  if(destTupleOffset >= RequireTupleCount(destArray.getNumberOfTuples()))
  {
    return MakeErrorResult(-2032, fmt::format("The destination tuple offset ({}) is not smaller than the total number of tuples in the destination array ({})", destTupleOffset,
                                              RequireTupleCount(destArray.getNumberOfTuples())));
  }

  const usize sourceNumComponents = inputArray.getNumberOfComponents();
  const usize numComponents = destArray.getNumberOfComponents();

  if(sourceNumComponents != numComponents)
  {
    return MakeErrorResult(-2033,
                           fmt::format("The number of components of the input array ({}) does not match the number of components of the destination array ({})", sourceNumComponents, numComponents));
  }

  auto elementsToCopy = totalSrcTuples * sourceNumComponents + destTupleOffset * numComponents;
  auto availableElements = RequireTupleCount(destArray.getNumberOfTuples()) * numComponents;
  if(elementsToCopy > availableElements)
  {
    return MakeErrorResult(-2034, fmt::format("The total number of elements to copy ({}) is larger than the total available elements ({}).", elementsToCopy, availableElements));
  }

  const usize numElements = totalSrcTuples * sourceNumComponents;
  if constexpr(requires { inputArray.getDataStoreRef(); })
  {
    const auto& srcStore = inputArray.getDataStoreRef();
    auto& dstStore = destArray.getDataStoreRef();
    const bool copyBackward = &srcStore == &dstStore && destTupleOffset > srcTupleOffset && destTupleOffset - srcTupleOffset < totalSrcTuples;
    if(srcStore.getStoreType() == IDataStore::StoreType::OutOfCore || dstStore.getStoreType() == IDataStore::StoreType::OutOfCore)
    {
      using ValueType = typename std::remove_reference_t<decltype(srcStore)>::value_type;
      constexpr usize k_ChunkSize = 65536;
      // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized I/O buffer; std::array cannot represent this extent.
      auto buffer = std::make_unique<ValueType[]>(std::min(numElements, k_ChunkSize));
      usize srcStart = srcTupleOffset * sourceNumComponents;
      usize dstStart = destTupleOffset * numComponents;
      for(usize remaining = numElements; remaining > 0;)
      {
        const usize count = std::min(k_ChunkSize, remaining);
        const usize offset = copyBackward ? remaining - count : numElements - remaining;
        auto readResult = srcStore.copyIntoBuffer(srcStart + offset, nonstd::span<ValueType>(buffer.get(), count));
        if(readResult.invalid())
        {
          return readResult;
        }
        auto writeResult = dstStore.copyFromBuffer(dstStart + offset, nonstd::span<const ValueType>(buffer.get(), count));
        if(writeResult.invalid())
        {
          return writeResult;
        }
        remaining -= count;
      }
    }
    else
    {
      auto srcBegin = inputArray.begin() + (srcTupleOffset * sourceNumComponents);
      auto srcEnd = srcBegin + numElements;
      auto dstBegin = destArray.begin() + (destTupleOffset * numComponents);
      if(copyBackward)
      {
        std::copy_backward(srcBegin, srcEnd, dstBegin + numElements);
      }
      else if(&srcStore != &dstStore || destTupleOffset != srcTupleOffset)
      {
        std::copy(srcBegin, srcEnd, dstBegin);
      }
    }
  }
  else
  {
    const bool copyBackward = &inputArray == &destArray && destTupleOffset > srcTupleOffset && destTupleOffset - srcTupleOffset < totalSrcTuples;
    auto srcBegin = inputArray.begin() + (srcTupleOffset * sourceNumComponents);
    auto srcEnd = srcBegin + numElements;
    auto dstBegin = destArray.begin() + (destTupleOffset * numComponents);
    if(copyBackward)
    {
      std::copy_backward(srcBegin, srcEnd, dstBegin + numElements);
    }
    else if(&inputArray != &destArray || destTupleOffset != srcTupleOffset)
    {
      std::copy(srcBegin, srcEnd, dstBegin);
    }
  }

  return {};
}

/**
 * @brief Copies a tuple range from vector storage into an array.
 * @tparam T Source value type.
 * @tparam K Destination array type.
 * @param src Source values.
 * @param dst Destination array.
 * @param dstTupleOffset First destination tuple.
 * @param srcTupleOffset First source tuple.
 * @param totalSrcTuples Tuple count to copy.
 * @param srcNumComponents Source component count.
 * @return Error if the destination range or component count is not valid.
 * @pre The source tuple range is valid.
 */
template <class T, class K>
[[nodiscard]] Result<> CopyData(const std::vector<T>& src, K& dst, usize dstTupleOffset, usize srcTupleOffset, usize totalSrcTuples, usize srcNumComponents)
{
  static_assert(std::is_same_v<T, typename K::value_type>, "Element type mismatch between std::vector<T> and DataArray<value_type>");

  const usize dstNumComponents = dst.getNumberOfComponents();
  if(srcNumComponents != dstNumComponents)
  {
    return MakeErrorResult(-2033, fmt::format("Component mismatch: source vector comps ({}) vs dest array comps ({})", srcNumComponents, dstNumComponents));
  }

  if(srcTupleOffset * srcNumComponents >= src.size())
  {
    return MakeErrorResult(-2032, fmt::format("Source tuple offset ({}) is not smaller than total source tuples ({})", srcTupleOffset, src.size() / srcNumComponents));
  }

  if(dstTupleOffset >= RequireTupleCount(dst.getNumberOfTuples()))
  {
    return MakeErrorResult(-2032, fmt::format("Destination tuple offset ({}) is not smaller than destination tuples ({})", dstTupleOffset, RequireTupleCount(dst.getNumberOfTuples())));
  }

  const usize dstAvailableElems = RequireTupleCount(dst.getNumberOfTuples()) * dstNumComponents;
  const usize elementsToCopy = totalSrcTuples * dstNumComponents + dstTupleOffset * dstNumComponents;
  if(elementsToCopy > dstAvailableElems)
  {
    return MakeErrorResult(-2034, fmt::format("The total number of elements to copy ({}) is larger than the total available elements ({}).", elementsToCopy, dstAvailableElems));
  }

  const usize numElements = totalSrcTuples * srcNumComponents;
  usize srcStart = srcTupleOffset * srcNumComponents;
  usize dstStart = dstTupleOffset * dstNumComponents;
  if constexpr(requires { dst.getDataStoreRef(); })
  {
    auto writeResult = dst.getDataStoreRef().copyFromBuffer(dstStart, nonstd::span<const T>(src.data() + srcStart, numElements));
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }
  else if constexpr(requires { dst.copyFromBuffer(dstStart, nonstd::span<const T>(src.data(), 1)); })
  {
    auto writeResult = dst.copyFromBuffer(dstStart, nonstd::span<const T>(src.data() + srcStart, numElements));
    if(writeResult.invalid())
    {
      return writeResult;
    }
  }
  else
  {
    auto srcBegin = src.begin() + srcStart;
    auto srcEnd = srcBegin + numElements;
    auto dstBegin = dst.begin() + dstStart;
    std::copy(srcBegin, srcEnd, dstBegin);
  }

  return {};
}

/**
 * @brief Copies a row-major multidimensional tuple block.
 * @tparam K Array type.
 * @param inputArray Source array.
 * @param destArray Destination array.
 * @param srcStart Source start tuple in each dimension.
 * @param dstStart Destination start tuple in each dimension.
 * @param extent Tuple count in each dimension.
 * @return Error if ranks, ranges, or component counts are not valid.
 * @pre destArray has the same tuple rank as inputArray.
 *
 * The layout is row-major. The last index is fastest.
 */
template <class K>
[[nodiscard]] Result<> CopyDataND(const K& inputArray, K& destArray, const std::vector<usize>& srcStart, const std::vector<usize>& dstStart, const std::vector<usize>& extent)
{
  const auto& inputShape = inputArray.getTupleShape().copyDimensions();
  const auto& destShape = destArray.getTupleShape().copyDimensions();
  const usize rank = inputShape.size();

  if(rank == 0)
  {
    return MakeErrorResult(-2030, "CopyDataND: Input array has no tuple dimensions (rank 0); unable to perform an N‑D copy.");
  }
  if(srcStart.size() != rank)
  {
    return MakeErrorResult(-2031, fmt::format("CopyDataND: srcStart length ({}) does not match input array rank ({}); provide one start index per dimension.", srcStart.size(), rank));
  }
  if(dstStart.size() != rank)
  {
    return MakeErrorResult(-2032, fmt::format("CopyDataND: dstStart length ({}) does not match input array rank ({}); provide one destination start index per dimension.", dstStart.size(), rank));
  }
  if(extent.size() != rank)
  {
    return MakeErrorResult(-2033, fmt::format("CopyDataND: extent length ({}) does not match input array rank ({}); provide one extent (tuple count) per dimension.", extent.size(), rank));
  }

  for(usize d = 0; d < rank; ++d)
  {
    if(srcStart[d] + extent[d] > inputShape[d])
    {
      return MakeErrorResult(-2034, fmt::format("CopyDataND: Source block exceeds bounds in dimension {} (srcStart={} + extent={} > srcSize={}).", d, srcStart[d], extent[d], inputShape[d]));
    }
    if(dstStart[d] + extent[d] > destShape[d])
    {
      return MakeErrorResult(-2035, fmt::format("CopyDataND: Destination block exceeds bounds in dimension {} (dstStart={} + extent={} > dstSize={}).", d, dstStart[d], extent[d], destShape[d]));
    }
  }

  const usize comps = inputArray.getNumberOfComponents();
  if(comps != destArray.getNumberOfComponents())
  {
    return MakeErrorResult(-2036, fmt::format("CopyDataND: Component count mismatch between source ({}) and destination ({}); both arrays must have identical component counts.", comps,
                                              destArray.getNumberOfComponents()));
  }

  std::vector<usize> currentIdx(rank, 0);
  const usize tuplesToCopy = std::accumulate(extent.begin(), extent.end(), usize{1}, std::multiplies<>());

  usize dstOffset = 0;
  for(usize n = 0; n < tuplesToCopy; ++n)
  {
    const usize srcLinearIdx = indexing::Flatten(currentIdx, inputShape) + indexing::Flatten(srcStart, inputShape);
    const usize dstLinearIdx = indexing::Flatten(dstStart, destShape) + dstOffset;

    if constexpr(std::is_same_v<K, StringArray>)
    {
      destArray[dstLinearIdx] = inputArray[srcLinearIdx];
    }
    else if constexpr(std::is_base_of_v<INeighborList, K>)
    {
      destArray.setList(static_cast<int32>(dstLinearIdx), inputArray.getList(static_cast<int32>(srcLinearIdx)));
    }
    else
    {
      auto copyResult = CopyData(inputArray, destArray, dstLinearIdx, srcLinearIdx, 1);
      if(copyResult.invalid())
      {
        return copyResult;
      }
    }

    indexing::IncrementLikeOdometer(currentIdx, extent);

    dstOffset++;
  }

  return {};
}

/**
 * @enum Direction
 * @brief Identifies an array append axis.
 */
enum class Direction
{
  X, ///< Selects the X axis.
  Y, ///< Selects the Y axis.
  Z  ///< Selects the Z axis.
};

/**
 * @brief Shifts data to make room along the X axis.
 * @tparam K Array type.
 * @param dataArray Array to shift.
 * @param originalDestDims Existing destination dimensions.
 * @param newDestDims Expanded destination dimensions.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from the tuple copies.
 *
 * The caller validates dimensions and capacity.
 */
template <class K>
[[nodiscard]] Result<> ShiftDataX(K& dataArray, const std::vector<usize>& originalDestDims, const std::vector<usize>& newDestDims, const ParallelTaskResult* taskResult = nullptr)
{
  auto shiftZDim = static_cast<int64>(newDestDims[0]);
  auto shiftYDim = static_cast<int64>(newDestDims[1]);
  auto shiftDestXDim = newDestDims[2];
  auto shiftSrcXDim = originalDestDims[2];

  for(int64 z = shiftZDim - 1; z >= 0; --z)
  {
    if(taskResult != nullptr && taskResult->shouldAbort())
    {
      return {};
    }
    for(int64 y = shiftYDim - 1; y >= 0; --y)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      usize srcOffset = (z * shiftYDim * shiftSrcXDim) + (y * shiftSrcXDim);
      usize destOffset = ((z * shiftYDim * shiftDestXDim) + (y * shiftDestXDim));
      if(srcOffset == destOffset)
      {
        continue;
      }

      auto result = CopyData(dataArray, dataArray, destOffset, srcOffset, shiftSrcXDim);
      if(result.invalid())
      {
        return result;
      }
    }
  }

  return {};
}

/**
 * @brief Shifts data to make room along the Y axis.
 * @tparam K Array type.
 * @param dataArray Array to shift.
 * @param originalDestDims Existing destination dimensions.
 * @param newDestDims Expanded destination dimensions.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from the tuple copies.
 *
 * The caller validates dimensions and capacity.
 */
template <class K>
[[nodiscard]] Result<> ShiftDataY(K& dataArray, const std::vector<usize>& originalDestDims, const std::vector<usize>& newDestDims, const ParallelTaskResult* taskResult = nullptr)
{
  auto shiftZDim = static_cast<int64>(newDestDims[0]);
  auto shiftDestYDim = newDestDims[1];
  auto shiftSrcYDim = static_cast<int64>(originalDestDims[1]);
  auto shiftXDim = newDestDims[2];

  for(int64 z = shiftZDim - 1; z >= 0; --z)
  {
    if(taskResult != nullptr && taskResult->shouldAbort())
    {
      return {};
    }
    for(int64 y = shiftSrcYDim - 1; y >= 0; --y)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      usize srcOffset = (z * shiftSrcYDim * shiftXDim) + (y * shiftXDim);
      usize destOffset = ((z * shiftDestYDim * shiftXDim) + (y * shiftXDim));
      if(srcOffset == destOffset)
      {
        continue;
      }

      auto result = CopyData(dataArray, dataArray, destOffset, srcOffset, shiftXDim);
      if(result.invalid())
      {
        return result;
      }
    }
  }

  return {};
}

/**
 * @brief Exchanges two element runs of equal length in a resident array.
 * @tparam K Array type.
 * @param destArray Array that holds both runs.
 * @param firstElement First element index of the first run.
 * @param secondElement First element index of the second run.
 * @param elementCount Element count of each run.
 *
 * The mirror step of each append axis exchanges a pair of runs. The X axis
 * exchanges one tuple, the Y axis one row, and the Z axis one slice. Only the
 * run length and the two offsets change, so all three axes call this function.
 * The out-of-core paths keep their own bulk transfer, because they must move
 * the values through a buffer.
 */
template <class K>
void MirrorSwapElementRun(K& destArray, usize firstElement, usize secondElement, usize elementCount)
{
  std::swap_ranges(destArray.begin() + firstElement, destArray.begin() + firstElement + elementCount, destArray.begin() + secondElement);
}

/**
 * @brief Appends arrays along the X axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param newDestDims Destination dimensions.
 * @param offset First X offset.
 * @param mirror True to mirror rows after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from tuple copies.
 *
 * The caller validates dimensions and capacity.
 */
template <class K>
[[nodiscard]] Result<> AppendDataX(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& newDestDims, usize offset,
                                   bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  auto appendZDim = static_cast<int64>(newDestDims[0]);
  auto appendYDim = static_cast<int64>(newDestDims[1]);
  auto appendDestXDim = newDestDims[2];

  for(int z = 0; z < appendZDim; ++z)
  {
    if(taskResult != nullptr && taskResult->shouldAbort())
    {
      return {};
    }
    for(int y = 0; y < appendYDim; ++y)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      usize xOffset = offset;
      for(usize i = 0; i < inputArrays.size(); ++i)
      {
        const K& inputArray = *inputArrays[i];
        auto appendSrcXDim = inputTupleShapes[i][2];
        usize srcOffset = (z * appendYDim * appendSrcXDim) + (y * appendSrcXDim);
        usize destOffset = ((z * appendYDim * appendDestXDim) + (y * appendDestXDim) + xOffset);
        auto result = CopyData(inputArray, destArray, destOffset, srcOffset, appendSrcXDim);
        if(result.invalid())
        {
          return result;
        }
        xOffset += inputTupleShapes[i][2];
      }

      if(mirror)
      {
        auto numComps = destArray.getNumberOfComponents();
        if constexpr(requires { destArray.getDataStoreRef(); })
        {
          if(destArray.getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore)
          {
            // The OOC path reverses one scanline in memory to avoid per-tuple storage I/O.
            using ValueType = typename std::remove_reference_t<decltype(destArray.getDataStoreRef())>::value_type;
            usize scanlineElements = appendDestXDim * numComps;
            // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized scanline; std::array cannot represent this extent.
            auto scanline = std::make_unique<ValueType[]>(scanlineElements);
            auto& store = destArray.getDataStoreRef();
            usize rowStart = ((z * appendYDim * appendDestXDim) + (y * appendDestXDim)) * numComps;
            auto readResult = store.copyIntoBuffer(rowStart, nonstd::span<ValueType>(scanline.get(), scanlineElements));
            if(readResult.invalid())
            {
              return readResult;
            }
            // Reverse complete tuples so component values remain together.
            for(usize x = 0; x < appendDestXDim / 2; ++x)
            {
              usize mirrorX = appendDestXDim - 1 - x;
              for(usize c = 0; c < numComps; ++c)
              {
                std::swap(scanline[x * numComps + c], scanline[mirrorX * numComps + c]);
              }
            }
            auto writeResult = store.copyFromBuffer(rowStart, nonstd::span<const ValueType>(scanline.get(), scanlineElements));
            if(writeResult.invalid())
            {
              return writeResult;
            }
            continue;
          }
        }
        for(usize x = 0; x < appendDestXDim / 2; ++x)
        {
          const usize tupleIdx = (z * appendYDim * appendDestXDim) + (y * appendDestXDim) + x;
          const usize mirrorTupleIdx = (z * appendYDim * appendDestXDim) + (y * appendDestXDim) + (appendDestXDim - 1 - x);
          MirrorSwapElementRun(destArray, tupleIdx * numComps, mirrorTupleIdx * numComps, numComps);
        }
      }
    }
  }

  return {};
}

/**
 * @brief Appends arrays along the Y axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param newDestDims Destination dimensions.
 * @param offset First Y offset.
 * @param mirror True to mirror rows after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from tuple copies.
 *
 * The caller validates dimensions and capacity.
 */
template <class K>
[[nodiscard]] Result<> AppendDataY(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& newDestDims, usize offset,
                                   bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  auto appendZDim = static_cast<int64>(newDestDims[0]);
  auto appendDestYDim = newDestDims[1];
  auto appendXDim = static_cast<int64>(newDestDims[2]);

  usize yOffset = offset;
  for(usize i = 0; i < inputArrays.size(); ++i)
  {
    if(taskResult != nullptr && taskResult->shouldAbort())
    {
      return {};
    }
    auto appendSrcYDim = inputTupleShapes[i][1];
    for(int z = 0; z < appendZDim; ++z)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      for(int y = 0; y < appendSrcYDim; ++y)
      {
        const K* inputArrayPtr = inputArrays[i];
        usize srcOffset = ((z * appendSrcYDim * appendXDim) + (y * appendXDim));
        usize destOffset = ((z * appendDestYDim * appendXDim) + ((y + yOffset) * appendXDim));
        auto result = CopyData(*inputArrayPtr, destArray, destOffset, srcOffset, appendXDim);
        if(result.invalid())
        {
          return result;
        }
      }
    }
    yOffset += inputTupleShapes[i][1];
  }

  if(mirror)
  {
    auto numComps = destArray.getNumberOfComponents();
    if constexpr(requires { destArray.getDataStoreRef(); })
    {
      if(destArray.getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore)
      {
        // The OOC path exchanges row pairs in bulk to avoid per-tuple storage I/O.
        using ValueType = typename std::remove_reference_t<decltype(destArray.getDataStoreRef())>::value_type;
        usize rowElements = static_cast<usize>(appendXDim) * numComps;
        // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized row; std::array cannot represent this extent.
        auto rowA = std::make_unique<ValueType[]>(rowElements);
        // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized row; std::array cannot represent this extent.
        auto rowB = std::make_unique<ValueType[]>(rowElements);
        auto& store = destArray.getDataStoreRef();
        for(int64 z = 0; z < appendZDim; ++z)
        {
          if(taskResult != nullptr && taskResult->shouldAbort())
          {
            return {};
          }
          for(usize y = 0; y < appendDestYDim / 2; ++y)
          {
            usize mirrorY = appendDestYDim - 1 - y;
            usize offsetA = (static_cast<usize>(z) * appendDestYDim * static_cast<usize>(appendXDim) + y * static_cast<usize>(appendXDim)) * numComps;
            usize offsetB = (static_cast<usize>(z) * appendDestYDim * static_cast<usize>(appendXDim) + mirrorY * static_cast<usize>(appendXDim)) * numComps;
            auto firstReadResult = store.copyIntoBuffer(offsetA, nonstd::span<ValueType>(rowA.get(), rowElements));
            if(firstReadResult.invalid())
            {
              return firstReadResult;
            }
            auto secondReadResult = store.copyIntoBuffer(offsetB, nonstd::span<ValueType>(rowB.get(), rowElements));
            if(secondReadResult.invalid())
            {
              return secondReadResult;
            }
            auto firstWriteResult = store.copyFromBuffer(offsetA, nonstd::span<const ValueType>(rowB.get(), rowElements));
            if(firstWriteResult.invalid())
            {
              return firstWriteResult;
            }
            auto secondWriteResult = store.copyFromBuffer(offsetB, nonstd::span<const ValueType>(rowA.get(), rowElements));
            if(secondWriteResult.invalid())
            {
              return secondWriteResult;
            }
          }
        }
        return {};
      }
    }
    for(int64 z = 0; z < appendZDim; ++z)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      for(usize y = 0; y < appendDestYDim / 2; ++y)
      {
        const usize mirrorY = appendDestYDim - 1 - y;
        const usize rowElements = static_cast<usize>(appendXDim) * numComps;
        const usize rowIdx = static_cast<usize>(z) * appendDestYDim * static_cast<usize>(appendXDim) + y * static_cast<usize>(appendXDim);
        const usize mirrorRowIdx = static_cast<usize>(z) * appendDestYDim * static_cast<usize>(appendXDim) + mirrorY * static_cast<usize>(appendXDim);
        MirrorSwapElementRun(destArray, rowIdx * numComps, mirrorRowIdx * numComps, rowElements);
      }
    }
  }

  return {};
}

/**
 * @brief Appends arrays along the Z axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param newDestDims Destination dimensions.
 * @param offset First Z offset.
 * @param mirror True to mirror slices after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from tuple copies.
 *
 * The caller validates dimensions and capacity.
 */
template <class K>
[[nodiscard]] Result<> AppendDataZ(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& newDestDims, usize offset,
                                   bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  usize destOffset = offset;
  for(usize i = 0; i < inputArrays.size(); ++i)
  {
    if(taskResult != nullptr && taskResult->shouldAbort())
    {
      return {};
    }
    const K* inputArrayPtr = inputArrays[i];
    auto totalInputTuples = std::accumulate(inputTupleShapes[i].begin(), inputTupleShapes[i].end(), static_cast<usize>(1), std::multiplies<>());
    auto result = CopyData(*inputArrayPtr, destArray, destOffset, 0, totalInputTuples);
    if(result.invalid())
    {
      return result;
    }
    destOffset += totalInputTuples;
  }

  if(mirror)
  {
    auto appendDestZDim = newDestDims[0];
    auto sliceTupleCount = newDestDims[1] * newDestDims[2];
    auto numComps = destArray.getNumberOfComponents();
    if constexpr(requires { destArray.getDataStoreRef(); })
    {
      if(destArray.getDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore)
      {
        // The OOC path exchanges whole slices to avoid per-tuple storage I/O.
        using ValueType = typename std::remove_reference_t<decltype(destArray.getDataStoreRef())>::value_type;
        usize sliceElements = sliceTupleCount * numComps;
        // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized slice; std::array cannot represent this extent.
        auto bufA = std::make_unique<ValueType[]>(sliceElements);
        // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- Runtime-sized slice; std::array cannot represent this extent.
        auto bufB = std::make_unique<ValueType[]>(sliceElements);
        auto& store = destArray.getDataStoreRef();
        for(usize i = 0; i < appendDestZDim / 2; ++i)
        {
          if(taskResult != nullptr && taskResult->shouldAbort())
          {
            return {};
          }
          usize offsetA = i * sliceElements;
          usize offsetB = (appendDestZDim - 1 - i) * sliceElements;
          auto firstReadResult = store.copyIntoBuffer(offsetA, nonstd::span<ValueType>(bufA.get(), sliceElements));
          if(firstReadResult.invalid())
          {
            return firstReadResult;
          }
          auto secondReadResult = store.copyIntoBuffer(offsetB, nonstd::span<ValueType>(bufB.get(), sliceElements));
          if(secondReadResult.invalid())
          {
            return secondReadResult;
          }
          auto firstWriteResult = store.copyFromBuffer(offsetA, nonstd::span<const ValueType>(bufB.get(), sliceElements));
          if(firstWriteResult.invalid())
          {
            return firstWriteResult;
          }
          auto secondWriteResult = store.copyFromBuffer(offsetB, nonstd::span<const ValueType>(bufA.get(), sliceElements));
          if(secondWriteResult.invalid())
          {
            return secondWriteResult;
          }
        }
        return {};
      }
    }
    for(usize i = 0; i < appendDestZDim / 2; ++i)
    {
      if(taskResult != nullptr && taskResult->shouldAbort())
      {
        return {};
      }
      const usize sliceElements = sliceTupleCount * numComps;
      const usize tupleIdx = i * sliceTupleCount;
      const usize mirrorTupleIdx = (appendDestZDim - 1 - i) * sliceTupleCount;
      MirrorSwapElementRun(destArray, tupleIdx * numComps, mirrorTupleIdx * numComps, sliceElements);
    }
  }

  return {};
}

/**
 * @brief Shifts and appends arrays along the X axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param originalDestDims Existing dimensions.
 * @param newDestDims Expanded dimensions.
 * @param mirror True to mirror rows after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from shifting or appending.
 */
template <class K>
[[nodiscard]] Result<> ShiftAndAppendDataX(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& originalDestDims,
                                           const std::vector<usize>& newDestDims, bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  auto result = ShiftDataX(destArray, originalDestDims, newDestDims, taskResult);
  if(result.invalid())
  {
    return result;
  }

  return AppendDataX(inputArrays, inputTupleShapes, destArray, newDestDims, originalDestDims[2], mirror, taskResult);
}

/**
 * @brief Shifts and appends arrays along the Y axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param originalDestDims Existing dimensions.
 * @param newDestDims Expanded dimensions.
 * @param mirror True to mirror rows after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from shifting or appending.
 */
template <class K>
[[nodiscard]] Result<> ShiftAndAppendDataY(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& originalDestDims,
                                           const std::vector<usize>& newDestDims, bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  auto result = ShiftDataY(destArray, originalDestDims, newDestDims, taskResult);
  if(result.invalid())
  {
    return result;
  }

  return AppendDataY(inputArrays, inputTupleShapes, destArray, newDestDims, originalDestDims[1], mirror, taskResult);
}

/**
 * @brief Appends arrays along a selected axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param originalDestDims Existing dimensions.
 * @param newDestDims Expanded dimensions.
 * @param direction Append axis.
 * @param mirror True to mirror after append.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from shifting or appending.
 */
template <class K>
[[nodiscard]] Result<> AppendData(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& originalDestDims,
                                  const std::vector<usize>& newDestDims, Direction direction = Direction::Z, bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  switch(direction)
  {
  case Direction::X: {
    return ShiftAndAppendDataX(inputArrays, inputTupleShapes, destArray, originalDestDims, newDestDims, mirror, taskResult);
  }
  case Direction::Y: {
    return ShiftAndAppendDataY(inputArrays, inputTupleShapes, destArray, originalDestDims, newDestDims, mirror, taskResult);
  }
  default: {
    auto totalTuples = std::accumulate(originalDestDims.begin(), originalDestDims.end(), static_cast<usize>(1), std::multiplies<>());
    return AppendDataZ(inputArrays, inputTupleShapes, destArray, newDestDims, totalTuples, mirror, taskResult);
  }
  }
}

/**
 * @brief Combines arrays along a selected axis.
 * @tparam K Array type.
 * @param inputArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param destArray Destination array.
 * @param newDestDims Destination dimensions.
 * @param direction Combine axis.
 * @param mirror True to mirror after combine.
 * @param taskResult Optional shared abort state for a parallel task.
 * @return Error from appending.
 */
template <class K>
[[nodiscard]] Result<> CombineData(const std::vector<const K*>& inputArrays, const std::vector<std::vector<usize>>& inputTupleShapes, K& destArray, const std::vector<usize>& newDestDims,
                                   Direction direction = Direction::Z, bool mirror = false, const ParallelTaskResult* taskResult = nullptr)
{
  switch(direction)
  {
  case Direction::X: {
    return AppendDataX(inputArrays, inputTupleShapes, destArray, newDestDims, 0, mirror, taskResult);
  }
  case Direction::Y: {
    return AppendDataY(inputArrays, inputTupleShapes, destArray, newDestDims, 0, mirror, taskResult);
  }
  default: {
    return AppendDataZ(inputArrays, inputTupleShapes, destArray, newDestDims, 0, mirror, taskResult);
  }
  }
}

/**
 * @class AppendArray
 * @brief Dispatches append operations for a selected value type.
 * @tparam T Array value type.
 */
template <typename T>
class AppendArray
{
public:
  /**
   * @brief Creates an append dispatcher.
   * @param destCellArray Destination array.
   * @param taskResult Stores the first error from all scheduled array tasks.
   * @param inputCellArrays Source arrays.
   * @param inputTupleShapes Source tuple dimensions.
   * @param originalDestDims Existing destination dimensions.
   * @param newDestDims Expanded destination dimensions.
   * @param direction Append axis.
   * @param mirror True to mirror after append.
   * @pre Source and destination arrays outlive this dispatcher.
   */
  AppendArray(IArray& destCellArray, ParallelTaskResult& taskResult, const std::vector<const IArray*>& inputCellArrays, const std::vector<std::vector<usize>>& inputTupleShapes,
              const std::vector<usize>& originalDestDims, const std::vector<usize>& newDestDims, Direction direction = Direction::Z, bool mirror = false)
  : m_ArrayType(destCellArray.getArrayType())
  , m_TaskResult(taskResult)
  , m_InputCellArrays(inputCellArrays)
  , m_InputTupleShapes(inputTupleShapes)
  , m_DestCellArray(&destCellArray)
  , m_OriginalDestDims(originalDestDims)
  , m_NewDestDims(newDestDims)
  , m_Direction(direction)
  , m_Mirror(mirror)
  {
  }

  /**
   * @brief Destroys the append dispatcher.
   */
  ~AppendArray() = default;

  /**
   * @brief Copies the append dispatcher.
   * @param other Append dispatcher to copy.
   */
  AppendArray(const AppendArray& other) = default;

  /**
   * @brief Moves the append dispatcher.
   * @param other Append dispatcher to move.
   */
  AppendArray(AppendArray&& other) noexcept = default;
  AppendArray& operator=(const AppendArray&) = delete;
  AppendArray& operator=(AppendArray&&) noexcept = delete;

  /**
   * @brief Appends the selected arrays and stores the first error.
   */
  void operator()() const
  {
    if(m_TaskResult.shouldAbort())
    {
      return;
    }

    Result<> result;
    if(m_ArrayType == IArray::ArrayType::NeighborListArray)
    {
      using NeighborListType = NeighborList<T>;
      auto* destArrayPtr = dynamic_cast<NeighborListType*>(m_DestCellArray);
      // NeighborList copies need an initialized destination list.
      if(destArrayPtr->getNumberOfLists() == 0 || destArrayPtr->getList(0).size() == 0)
      {
        destArrayPtr->addEntry(RequireTupleCount(destArrayPtr->getNumberOfTuples()) - 1, 0);
      }

      std::vector<const NeighborListType*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const NeighborListType* { return dynamic_cast<const NeighborListType*>(elem); });

      result = AppendData<NeighborListType>(castedArrays, m_InputTupleShapes, *destArrayPtr, m_OriginalDestDims, m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    else if(m_ArrayType == IArray::ArrayType::DataArray)
    {
      using DataArrayType = DataArray<T>;
      std::vector<const DataArrayType*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const DataArrayType* { return dynamic_cast<const DataArrayType*>(elem); });
      result = AppendData<DataArrayType>(castedArrays, m_InputTupleShapes, *dynamic_cast<DataArrayType*>(m_DestCellArray), m_OriginalDestDims, m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    else if(m_ArrayType == IArray::ArrayType::StringArray)
    {
      std::vector<const StringArray*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const StringArray* { return dynamic_cast<const StringArray*>(elem); });
      result = AppendData<StringArray>(castedArrays, m_InputTupleShapes, *dynamic_cast<StringArray*>(m_DestCellArray), m_OriginalDestDims, m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    m_TaskResult.store(std::move(result));
  }

private:
  IArray::ArrayType m_ArrayType = IArray::ArrayType::Any;
  ParallelTaskResult& m_TaskResult;
  std::vector<const IArray*> m_InputCellArrays;
  std::vector<std::vector<usize>> m_InputTupleShapes;
  IArray* m_DestCellArray = nullptr;
  std::vector<usize> m_OriginalDestDims;
  std::vector<usize> m_NewDestDims;
  Direction m_Direction = Direction::Z;
  bool m_Mirror = false;
};

/**
 * @class CombineArrays
 * @brief Dispatches combine operations for a selected value type.
 * @tparam T Array value type.
 */
template <typename T>
class CombineArrays
{
public:
  /**
   * @brief Creates a combine dispatcher.
   * @param destCellArray Destination array.
   * @param taskResult Stores the first error from all scheduled array tasks.
   * @param inputCellArrays Source arrays.
   * @param inputTupleShapes Source tuple dimensions.
   * @param newDestDims Destination dimensions.
   * @param direction Combine axis.
   * @param mirror True to mirror after combine.
   * @pre Source and destination arrays outlive this dispatcher.
   */
  CombineArrays(IArray& destCellArray, ParallelTaskResult& taskResult, const std::vector<const IArray*>& inputCellArrays, const std::vector<std::vector<usize>>& inputTupleShapes,
                const std::vector<usize>& newDestDims, Direction direction = Direction::Z, bool mirror = false)
  : m_ArrayType(destCellArray.getArrayType())
  , m_TaskResult(taskResult)
  , m_InputCellArrays(inputCellArrays)
  , m_InputTupleShapes(inputTupleShapes)
  , m_NewDestDims(newDestDims)
  , m_DestCellArray(&destCellArray)
  , m_Direction(direction)
  , m_Mirror(mirror)
  {
  }

  /**
   * @brief Destroys the combine dispatcher.
   */
  ~CombineArrays() = default;

  /**
   * @brief Copies the combine dispatcher.
   * @param other Combine dispatcher to copy.
   */
  CombineArrays(const CombineArrays& other) = default;

  /**
   * @brief Moves the combine dispatcher.
   * @param other Combine dispatcher to move.
   */
  CombineArrays(CombineArrays&& other) noexcept = default;
  CombineArrays& operator=(const CombineArrays&) = delete;
  CombineArrays& operator=(CombineArrays&&) noexcept = delete;

  /**
   * @brief Combines the selected arrays and stores the first error.
   */
  void operator()() const
  {
    if(m_TaskResult.shouldAbort())
    {
      return;
    }

    Result<> result;
    if(m_ArrayType == IArray::ArrayType::NeighborListArray)
    {
      using NeighborListTType = NeighborList<T>;
      auto* destArrayPtr = dynamic_cast<NeighborListTType*>(m_DestCellArray);
      // NeighborList copies need an initialized destination list.
      if(destArrayPtr->getVectors().empty() || destArrayPtr->getList(0).empty())
      {
        destArrayPtr->addEntry(RequireTupleCount(destArrayPtr->getNumberOfTuples()) - 1, 0);
      }
      std::vector<const NeighborListTType*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const NeighborListTType* { return dynamic_cast<const NeighborListTType*>(elem); });
      result = CombineData<NeighborListTType>(castedArrays, m_InputTupleShapes, *destArrayPtr, m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    else if(m_ArrayType == IArray::ArrayType::DataArray)
    {
      using DataArrayType = DataArray<T>;
      std::vector<const DataArrayType*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const DataArrayType* { return dynamic_cast<const DataArrayType*>(elem); });
      result = CombineData<DataArrayType>(castedArrays, m_InputTupleShapes, *dynamic_cast<DataArrayType*>(m_DestCellArray), m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    else if(m_ArrayType == IArray::ArrayType::StringArray)
    {
      std::vector<const StringArray*> castedArrays;
      castedArrays.reserve(m_InputCellArrays.size());
      std::transform(m_InputCellArrays.begin(), m_InputCellArrays.end(), std::back_inserter(castedArrays),
                     [](const IArray* elem) -> const StringArray* { return dynamic_cast<const StringArray*>(elem); });
      result = CombineData<StringArray>(castedArrays, m_InputTupleShapes, *dynamic_cast<StringArray*>(m_DestCellArray), m_NewDestDims, m_Direction, m_Mirror, &m_TaskResult);
    }
    m_TaskResult.store(std::move(result));
  }

private:
  IArray::ArrayType m_ArrayType = IArray::ArrayType::Any;
  ParallelTaskResult& m_TaskResult;
  std::vector<const IArray*> m_InputCellArrays;
  std::vector<std::vector<usize>> m_InputTupleShapes;
  std::vector<usize> m_NewDestDims;
  IArray* m_DestCellArray = nullptr;
  Direction m_Direction = Direction::Z;
  bool m_Mirror = false;
};

/**
 * @class CopyUsingIndexList
 * @brief Copies arrays through a destination-to-source index map.
 * @tparam T Array value type.
 *
 * Large index maps require memory proportional to destination tuple count.
 */
template <typename T>
class CopyUsingIndexList
{
public:
  /**
   * @brief Creates an index-map copy dispatcher.
   * @param destCellArray Destination array.
   * @param taskResult Stores the first error from all scheduled array tasks.
   * @param inputCellArray Source array.
   * @param newToOldIndices Destination-to-source index map.
   * @pre Source and destination arrays and newToOldIndices storage outlive this dispatcher.
   */
  CopyUsingIndexList(IArray& destCellArray, ParallelTaskResult& taskResult, const IArray& inputCellArray, const nonstd::span<const int64>& newToOldIndices)
  : m_ArrayType(destCellArray.getArrayType())
  , m_TaskResult(taskResult)
  , m_InputCellArray(&inputCellArray)
  , m_DestCellArray(&destCellArray)
  , m_NewToOldIndices(newToOldIndices)
  {
  }

  /**
   * @brief Destroys the index-map copy dispatcher.
   */
  ~CopyUsingIndexList() = default;

  /**
   * @brief Copies the index-map copy dispatcher.
   * @param other Index-map copy dispatcher to copy.
   */
  CopyUsingIndexList(const CopyUsingIndexList& other) = default;

  /**
   * @brief Moves the index-map copy dispatcher.
   * @param other Index-map copy dispatcher to move.
   */
  CopyUsingIndexList(CopyUsingIndexList&& other) noexcept = default;
  CopyUsingIndexList& operator=(const CopyUsingIndexList&) = delete;
  CopyUsingIndexList& operator=(CopyUsingIndexList&&) noexcept = delete;

  /**
   * @brief Copies mapped values and stores the first error.
   */
  void operator()() const
  {
    if(m_TaskResult.shouldAbort())
    {
      return;
    }
    m_TaskResult.store(convert());
  }

private:
  /**
   * @brief Copies mapped values and initializes invalid mappings.
   * @return Error from the first tuple copy that fails.
   */
  Result<> convert() const
  {
    for(usize i = 0; i < m_NewToOldIndices.size(); i++)
    {
      if(m_TaskResult.shouldAbort())
      {
        return {};
      }
      int64 oldIndexI = m_NewToOldIndices[i];
      Result<> copySucceeded;
      if(m_ArrayType == IArray::ArrayType::NeighborListArray)
      {
        // The bool copy path must not instantiate the unsupported NeighborList<bool> type.
        if constexpr(!std::is_same_v<T, bool>)
        {
          using NeighborListTType = NeighborList<T>;
          auto* destArrayPtr = dynamic_cast<NeighborListTType*>(m_DestCellArray);
          // The destination list must be initialized before the tuple copy.
          destArrayPtr->setList(i, typename NeighborListTType::SharedVectorType(new typename NeighborListTType::VectorType));
          if(oldIndexI >= 0)
          {
            copySucceeded = CopyData<NeighborListTType>(*dynamic_cast<const NeighborListTType*>(m_InputCellArray), *destArrayPtr, i, oldIndexI, 1);
          }
        }
      }
      else if(m_ArrayType == IArray::ArrayType::DataArray)
      {
        using DataArrayType = DataArray<T>;
        auto* destArrayPtr = dynamic_cast<DataArrayType*>(m_DestCellArray);
        if(oldIndexI >= 0)
        {
          copySucceeded = CopyData<DataArrayType>(*dynamic_cast<const DataArrayType*>(m_InputCellArray), *destArrayPtr, i, oldIndexI, 1);
        }
        else
        {
          destArrayPtr->initializeTuple(i, 0);
        }
      }
      else if(m_ArrayType == IArray::ArrayType::StringArray)
      {
        auto destArray = *dynamic_cast<StringArray*>(m_DestCellArray);
        if(oldIndexI >= 0)
        {
          copySucceeded = CopyData<StringArray>(*dynamic_cast<const StringArray*>(m_InputCellArray), destArray, i, oldIndexI, 1);
        }
        else
        {
          destArray[i] = "";
        }
      }

      if(copySucceeded.invalid())
      {
        return copySucceeded;
      }
    }
    return {};
  }

  IArray::ArrayType m_ArrayType = IArray::ArrayType::Any;
  ParallelTaskResult& m_TaskResult;
  const IArray* m_InputCellArray = nullptr;
  IArray* m_DestCellArray = nullptr;
  nonstd::span<const int64> m_NewToOldIndices;
};

namespace
{
/**
 * @brief Maps ImageGeom coordinates to RectGrid bins on one axis.
 * @param dimSize Destination coordinate count.
 * @param originComp ImageGeom origin on this axis.
 * @param spacingComp ImageGeom spacing on this axis.
 * @param halfSpacingComp Half spacing for voxel-center sampling.
 * @param gridValues Monotonic RectGrid bounds.
 * @return One RectGrid bin index for each destination coordinate.
 *
 * Axis-aligned geometry lets the utility precompute one mapping per axis position.
 */
std::vector<usize> ComputeAxisBinIndices(usize dimSize, float32 originComp, float32 spacingComp, float32 halfSpacingComp, const Float32ArrayType& gridValues)
{
  std::vector<usize> binIndices(dimSize, 0);
  const usize gridValueCount = gridValues.size();
  usize gridIdxStart = 1;
  for(usize i = 0; i < dimSize; i++)
  {
    const float32 coord = originComp + (static_cast<float32>(i) * spacingComp) + halfSpacingComp;
    for(usize gridIdx = gridIdxStart; gridIdx < gridValueCount; gridIdx++)
    {
      if(coord > gridValues.at(gridIdx - 1) && coord <= gridValues.at(gridIdx))
      {
        binIndices[i] = gridIdx - 1;
        gridIdxStart = gridIdx;
        break;
      }
    }
  }
  return binIndices;
}
} // namespace

/**
 * @class MapRectGridDataToImageData
 * @brief Maps RectGrid array values to ImageGeom cells.
 * @tparam T Array value type.
 */
template <typename T>
class MapRectGridDataToImageData
{
public:
  /**
   * @brief Creates a RectGrid-to-ImageGeom mapper.
   * @param destCellArray Destination array.
   * @param taskResult Stores the first error from all scheduled array tasks.
   * @param inputCellArray Source array.
   * @param origin ImageGeom origin.
   * @param imageGeoDims ImageGeom dimensions.
   * @param imageGeoSpacing ImageGeom spacing.
   * @param rectGridDims RectGrid dimensions.
   * @param xGridValues RectGrid X bounds.
   * @param yGridValues RectGrid Y bounds.
   * @param zGridValues RectGrid Z bounds.
   * @pre Source and destination arrays and grid-value arrays outlive this mapper.
   * @pre xGridValues, yGridValues, and zGridValues are not null.
   */
  MapRectGridDataToImageData(IArray& destCellArray, ParallelTaskResult& taskResult, const IArray& inputCellArray, FloatVec3Type origin, SizeVec3Type imageGeoDims,
                             const std::vector<float32>& imageGeoSpacing, SizeVec3Type rectGridDims, const Float32ArrayType* xGridValues, const Float32ArrayType* yGridValues,
                             const Float32ArrayType* zGridValues)
  : m_ArrayType(destCellArray.getArrayType())
  , m_TaskResult(taskResult)
  , m_InputCellArray(&inputCellArray)
  , m_DestCellArray(&destCellArray)
  , m_Origin(std::move(origin))
  , m_ImageGeomDims(std::move(imageGeoDims))
  , m_ImageGeomSpacing(imageGeoSpacing)
  , m_RectGridDims(std::move(rectGridDims))
  , m_XGridValues(xGridValues)
  , m_YGridValues(yGridValues)
  , m_ZGridValues(zGridValues)
  , m_HalfSpacing(FloatVec3Type{imageGeoSpacing[0] * 0.5f, imageGeoSpacing[1] * 0.5f, imageGeoSpacing[2] * 0.5f})
  {
  }

  /**
   * @brief Destroys the RectGrid-to-ImageGeom mapper.
   */
  ~MapRectGridDataToImageData() = default;

  /**
   * @brief Copies the RectGrid-to-ImageGeom mapper.
   * @param other RectGrid-to-ImageGeom mapper to copy.
   */
  MapRectGridDataToImageData(const MapRectGridDataToImageData& other) = default;

  /**
   * @brief Moves the RectGrid-to-ImageGeom mapper.
   * @param other RectGrid-to-ImageGeom mapper to move.
   */
  MapRectGridDataToImageData(MapRectGridDataToImageData&& other) noexcept = default;
  MapRectGridDataToImageData& operator=(const MapRectGridDataToImageData&) = delete;
  MapRectGridDataToImageData& operator=(MapRectGridDataToImageData&&) noexcept = delete;

  /**
   * @brief Maps every destination cell and stores the first error.
   *
   * DataArrays use bulk buffers. Variable-length arrays use tuple copies.
   */
  void operator()() const
  {
    if(m_TaskResult.shouldAbort())
    {
      return;
    }

    // Axis maps are reused across every row and slice.
    const std::vector<usize> zIndices = ComputeAxisBinIndices(m_ImageGeomDims[2], m_Origin[2], m_ImageGeomSpacing[2], m_HalfSpacing[2], *m_ZGridValues);
    const std::vector<usize> yIndices = ComputeAxisBinIndices(m_ImageGeomDims[1], m_Origin[1], m_ImageGeomSpacing[1], m_HalfSpacing[1], *m_YGridValues);
    const std::vector<usize> xIndices = ComputeAxisBinIndices(m_ImageGeomDims[0], m_Origin[0], m_ImageGeomSpacing[0], m_HalfSpacing[0], *m_XGridValues);

    if(m_ArrayType == IArray::ArrayType::DataArray)
    {
      m_TaskResult.store(mapDataArray(zIndices, yIndices, xIndices));
    }
    else
    {
      m_TaskResult.store(mapVariableLengthArray(zIndices, yIndices, xIndices));
    }
  }

private:
  /**
   * @brief Maps numeric arrays with bounded row buffers.
   * @param zIndices Source Z index for each destination Z index.
   * @param yIndices Source Y index for each destination Y index.
   * @param xIndices Source X index for each destination X index.
   * @return Error from the first bulk store operation that fails.
   *
   * One source row can serve repeated destination rows. Row buffers avoid
   * per-voxel cache access and remain bounded by axis dimensions.
   */
  Result<> mapDataArray(const std::vector<usize>& zIndices, const std::vector<usize>& yIndices, const std::vector<usize>& xIndices) const
  {
    auto* destArrayPtr = dynamic_cast<DataArray<T>*>(m_DestCellArray);
    const auto* srcArrayPtr = dynamic_cast<const DataArray<T>*>(m_InputCellArray);
    auto& destStore = destArrayPtr->getDataStoreRef();
    const auto& srcStore = srcArrayPtr->getDataStoreRef();

    const usize numComponents = destArrayPtr->getNumberOfComponents();
    const usize destRowLength = m_ImageGeomDims[0] * numComponents;
    const usize srcRowLength = m_RectGridDims[0] * numComponents;

    ScratchBuffer<T> destRowBuffer(destRowLength);
    ScratchBuffer<T> srcRowBuffer(srcRowLength);

    bool haveCachedSrcRow = false;
    usize cachedYIndex = 0;
    usize cachedZIndex = 0;

    for(usize z = 0; z < m_ImageGeomDims[2]; z++)
    {
      if(m_TaskResult.shouldAbort())
      {
        return {};
      }
      const usize zIndex = zIndices[z];
      for(usize y = 0; y < m_ImageGeomDims[1]; y++)
      {
        const usize yIndex = yIndices[y];

        // Reuse a source row when consecutive destination rows map to it.
        if(!haveCachedSrcRow || yIndex != cachedYIndex || zIndex != cachedZIndex)
        {
          const usize srcRowStart = ((m_RectGridDims[0] * m_RectGridDims[1] * zIndex) + (m_RectGridDims[0] * yIndex)) * numComponents;
          auto readResult = srcStore.copyIntoBuffer(srcRowStart, nonstd::span<T>(srcRowBuffer.data(), srcRowLength));
          if(readResult.invalid())
          {
            return readResult;
          }
          cachedYIndex = yIndex;
          cachedZIndex = zIndex;
          haveCachedSrcRow = true;
        }

        // Zero the row once, then copy only the tuples that have a source. Keeps the fill out of the
        // per-tuple loop.
        std::fill_n(destRowBuffer.data(), destRowLength, static_cast<T>(0));
        for(usize x = 0; x < m_ImageGeomDims[0]; x++)
        {
          const usize xIndex = xIndices[x];
          const int64 rectGridIndex = static_cast<int64>((m_RectGridDims[0] * m_RectGridDims[1] * zIndex) + (m_RectGridDims[0] * yIndex) + xIndex);
          if(rectGridIndex >= 0)
          {
            const T* srcTuplePtr = srcRowBuffer.data() + (xIndex * numComponents);
            std::copy_n(srcTuplePtr, numComponents, destRowBuffer.data() + (x * numComponents));
          }
        }

        const usize destRowStart = ((z * m_ImageGeomDims[1] * m_ImageGeomDims[0]) + (y * m_ImageGeomDims[0])) * numComponents;
        auto writeResult = destStore.copyFromBuffer(destRowStart, nonstd::span<const T>(destRowBuffer.data(), destRowLength));
        if(writeResult.invalid())
        {
          return writeResult;
        }
      }
    }
    return {};
  }

  /**
   * @brief Maps variable-length arrays with tuple copies.
   * @param zIndices Source Z index for each destination Z index.
   * @param yIndices Source Y index for each destination Y index.
   * @param xIndices Source X index for each destination X index.
   * @return Error from the first tuple copy that fails.
   *
   * Variable-length tuples cannot use fixed row buffers. Axis maps still avoid
   * repeated geometry searches.
   */
  Result<> mapVariableLengthArray(const std::vector<usize>& zIndices, const std::vector<usize>& yIndices, const std::vector<usize>& xIndices) const
  {
    usize imageIndex = 0;
    for(usize z = 0; z < m_ImageGeomDims[2]; z++)
    {
      if(m_TaskResult.shouldAbort())
      {
        return {};
      }
      const usize zIndex = zIndices[z];
      for(usize y = 0; y < m_ImageGeomDims[1]; y++)
      {
        const usize yIndex = yIndices[y];
        for(usize x = 0; x < m_ImageGeomDims[0]; x++)
        {
          const usize xIndex = xIndices[x];

          const int64 rectGridIndex = static_cast<int64>((m_RectGridDims[0] * m_RectGridDims[1] * zIndex) + (m_RectGridDims[0] * yIndex) + xIndex);

          Result<> copySucceeded;
          // NeighborList has no bool instantiation, and every bool cell array is a DataArray, so the
          // NeighborList branch is compiled out for T == bool to keep the bool mapper linkable.
          if constexpr(!std::is_same_v<T, bool>)
          {
            if(m_ArrayType == IArray::ArrayType::NeighborListArray)
            {
              using NeighborListTType = NeighborList<T>;
              auto* destArrayPtr = dynamic_cast<NeighborListTType*>(m_DestCellArray);
              // NeighborList tuple copies require an initialized destination list.
              destArrayPtr->setList(imageIndex, typename NeighborListTType::SharedVectorType(new typename NeighborListTType::VectorType));
              if(rectGridIndex >= 0)
              {
                copySucceeded = CopyData<NeighborListTType>(*dynamic_cast<const NeighborListTType*>(m_InputCellArray), *destArrayPtr, imageIndex, rectGridIndex, 1);
              }
            }
          }
          if(m_ArrayType == IArray::ArrayType::StringArray)
          {
            auto destArray = *dynamic_cast<StringArray*>(m_DestCellArray);
            if(rectGridIndex >= 0)
            {
              copySucceeded = CopyData<StringArray>(*dynamic_cast<const StringArray*>(m_InputCellArray), destArray, imageIndex, rectGridIndex, 1);
            }
            else
            {
              destArray[imageIndex] = "";
            }
          }
          if(copySucceeded.invalid())
          {
            return copySucceeded;
          }

          ++imageIndex;
        }
      }
    }
    return {};
  }

  IArray::ArrayType m_ArrayType = IArray::ArrayType::Any;
  ParallelTaskResult& m_TaskResult;
  const IArray* m_InputCellArray = nullptr;
  IArray* m_DestCellArray = nullptr;
  const FloatVec3Type m_Origin;
  const SizeVec3Type m_ImageGeomDims;
  const std::vector<float32> m_ImageGeomSpacing;
  const SizeVec3Type m_RectGridDims;
  const Float32ArrayType* m_XGridValues = nullptr;
  const Float32ArrayType* m_YGridValues = nullptr;
  const Float32ArrayType* m_ZGridValues = nullptr;
  const FloatVec3Type m_HalfSpacing;
};

/**
 * @brief Appends bool arrays through the bool-specific path.
 * @param destCellArray Destination bool array.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param inputCellArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param originalDestDims Existing destination dimensions.
 * @param newDestDims Expanded destination dimensions.
 * @param direction Append axis.
 * @param mirror True to mirror after append.
 */
inline void RunAppendBoolAppend(IArray& destCellArray, ParallelTaskResult& taskResult, const std::vector<const IArray*>& inputCellArrays, const std::vector<std::vector<usize>>& inputTupleShapes,
                                const std::vector<usize>& originalDestDims, const std::vector<usize>& newDestDims, Direction direction = Direction::Z, bool mirror = false)
{
  using DataArrayType = DataArray<bool>;
  std::vector<const DataArrayType*> castedArrays;
  castedArrays.reserve(inputTupleShapes.size());
  std::ranges::transform(inputCellArrays, std::back_inserter(castedArrays), [](const IArray* elem) -> const DataArrayType* { return dynamic_cast<const DataArrayType*>(elem); });
  taskResult.store(AppendData<DataArrayType>(castedArrays, inputTupleShapes, *dynamic_cast<DataArrayType*>(&destCellArray), originalDestDims, newDestDims, direction, mirror, &taskResult));
}

/**
 * @brief Combines bool arrays through the bool-specific path.
 * @param destCellArray Destination bool array.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param inputCellArrays Source arrays.
 * @param inputTupleShapes Source tuple dimensions.
 * @param newDestDims Destination dimensions.
 * @param direction Combine axis.
 * @param mirror True to mirror after combine.
 */
inline void RunCombineBoolAppend(IArray& destCellArray, ParallelTaskResult& taskResult, const std::vector<const IArray*>& inputCellArrays, const std::vector<std::vector<usize>>& inputTupleShapes,
                                 const std::vector<usize>& newDestDims, Direction direction = Direction::Z, bool mirror = false)
{
  using DataArrayType = DataArray<bool>;
  std::vector<const DataArrayType*> castedArrays;
  castedArrays.reserve(inputCellArrays.size());
  std::ranges::transform(inputCellArrays, std::back_inserter(castedArrays), [](const IArray* elem) -> const DataArrayType* { return dynamic_cast<const DataArrayType*>(elem); });
  taskResult.store(CombineData<DataArrayType>(castedArrays, inputTupleShapes, *dynamic_cast<DataArrayType*>(&destCellArray), newDestDims, direction, mirror, &taskResult));
}

/**
 * @brief Copies bool arrays through the bool-specific index-map path.
 * @param destCellArray Destination bool array.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param inputCellArray Source bool array.
 * @param newToOldIndices Destination-to-source index map.
 * @pre destCellArray and inputCellArray identify DataArray<bool> objects.
 * @note The function executes synchronously.
 */
inline void RunBoolCopyUsingIndexList(IArray& destCellArray, ParallelTaskResult& taskResult, const IArray& inputCellArray, const nonstd::span<const int64>& newToOldIndices)
{
  using DataArrayType = DataArray<bool>;
  CopyUsingIndexList<bool>(*dynamic_cast<DataArrayType*>(&destCellArray), taskResult, *dynamic_cast<const DataArrayType*>(&inputCellArray), newToOldIndices)();
}

/**
 * @brief Maps bool arrays through the bool-specific RectGrid path.
 * @param destCellArray Destination bool array.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param inputCellArray Source bool array.
 * @param origin ImageGeom origin.
 * @param imageGeoDims ImageGeom dimensions.
 * @param imageGeoSpacing ImageGeom spacing.
 * @param rectGridDims RectGrid dimensions.
 * @param xGridValues RectGrid X bounds.
 * @param yGridValues RectGrid Y bounds.
 * @param zGridValues RectGrid Z bounds.
 * @pre destCellArray and inputCellArray identify DataArray<bool> objects.
 * @note The function executes synchronously.
 */
inline void RunBoolMapRectToImage(IArray& destCellArray, ParallelTaskResult& taskResult, const IArray& inputCellArray, const FloatVec3Type& origin, const SizeVec3Type& imageGeoDims,
                                  const std::vector<float32>& imageGeoSpacing, const SizeVec3Type& rectGridDims, const Float32ArrayType* xGridValues, const Float32ArrayType* yGridValues,
                                  const Float32ArrayType* zGridValues)
{
  using DataArrayType = DataArray<bool>;
  MapRectGridDataToImageData<bool>(*dynamic_cast<DataArrayType*>(&destCellArray), taskResult, *dynamic_cast<const DataArrayType*>(&inputCellArray), origin, imageGeoDims, imageGeoSpacing, rectGridDims,
                                   xGridValues, yGridValues, zGridValues)();
}

/**
 * @brief Selects an append dispatcher by destination array type.
 * @tparam ParallelRunnerT Parallel runner type.
 * @tparam ArgsT Forwarded append arguments.
 * @param destArray Destination array.
 * @param runner Parallel runner.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param args Forwarded append arguments.
 *
 * Boolean arrays run directly because their specialized path does not use runner.
 */
template <class ParallelRunnerT, class... ArgsT>
void RunParallelAppend(IArray& destArray, ParallelRunnerT&& runner, ParallelTaskResult& taskResult, ArgsT&&... args)
{
  const IArray::ArrayType arrayType = destArray.getArrayType();
  DataType dataType = DataType::int32;
  if(arrayType == IArray::ArrayType::NeighborListArray)
  {
    dataType = dynamic_cast<INeighborList&>(destArray).getDataType();
  }
  if(arrayType == IArray::ArrayType::DataArray)
  {
    dataType = dynamic_cast<IDataArray&>(destArray).getDataType();
    if(dataType == DataType::boolean)
    {
      RunAppendBoolAppend(destArray, taskResult, std::forward<ArgsT>(args)...);
      return;
    }
  }

  ExecuteParallelFunction<AppendArray, NoBooleanType>(dataType, std::forward<ParallelRunnerT>(runner), destArray, taskResult, std::forward<ArgsT>(args)...);
}

/**
 * @brief Selects a combine dispatcher by destination array type.
 * @tparam ParallelRunnerT Parallel runner type.
 * @tparam ArgsT Forwarded combine arguments.
 * @param destArray Destination array.
 * @param runner Parallel runner.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param args Forwarded combine arguments.
 *
 * Boolean arrays run directly because their specialized path does not use runner.
 */
template <class ParallelRunnerT, class... ArgsT>
void RunParallelCombine(IArray& destArray, ParallelRunnerT&& runner, ParallelTaskResult& taskResult, ArgsT&&... args)
{
  const IArray::ArrayType arrayType = destArray.getArrayType();
  DataType dataType = DataType::int32;
  if(arrayType == IArray::ArrayType::NeighborListArray)
  {
    dataType = dynamic_cast<INeighborList&>(destArray).getDataType();
  }
  if(arrayType == IArray::ArrayType::DataArray)
  {
    dataType = dynamic_cast<IDataArray&>(destArray).getDataType();
    if(dataType == DataType::boolean)
    {
      RunCombineBoolAppend(destArray, taskResult, std::forward<ArgsT>(args)...);
      return;
    }
  }

  ExecuteParallelFunction<CombineArrays, NoBooleanType>(dataType, std::forward<ParallelRunnerT>(runner), destArray, taskResult, std::forward<ArgsT>(args)...);
}

/**
 * @brief Selects an index-map copy dispatcher by destination array type.
 * @tparam ParallelRunnerT Parallel runner type.
 * @tparam ArgsT Forwarded copy arguments.
 * @param destArray Destination array.
 * @param runner Parallel runner.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param args Forwarded copy arguments.
 *
 * Large index maps require memory proportional to destination tuple count.
 * For bool arrays, the specialized wrapper executes synchronously.
 */
template <class ParallelRunnerT, class... ArgsT>
void RunParallelCopyUsingIndexList(IArray& destArray, ParallelRunnerT&& runner, ParallelTaskResult& taskResult, ArgsT&&... args)
{
  const IArray::ArrayType arrayType = destArray.getArrayType();
  DataType dataType = DataType::int32;
  if(arrayType == IArray::ArrayType::NeighborListArray)
  {
    dataType = dynamic_cast<INeighborList&>(destArray).getDataType();
  }
  if(arrayType == IArray::ArrayType::DataArray)
  {
    dataType = dynamic_cast<IDataArray&>(destArray).getDataType();
    if(dataType == DataType::boolean)
    {
      RunBoolCopyUsingIndexList(destArray, taskResult, std::forward<ArgsT>(args)...);
      return;
    }
  }

  ExecuteParallelFunction<CopyUsingIndexList, NoBooleanType>(dataType, std::forward<ParallelRunnerT>(runner), destArray, taskResult, std::forward<ArgsT>(args)...);
}

/**
 * @brief Selects a RectGrid mapping dispatcher by destination array type.
 * @tparam ParallelRunnerT Parallel runner type.
 * @tparam ArgsT Forwarded mapping arguments.
 * @param destArray Destination array.
 * @param runner Parallel runner.
 * @param taskResult Stores the first error from all scheduled array tasks.
 * @param args Forwarded mapping arguments.
 *
 * For bool arrays, the specialized wrapper executes synchronously.
 */
template <class ParallelRunnerT, class... ArgsT>
void RunParallelMapRectToImage(IArray& destArray, ParallelRunnerT&& runner, ParallelTaskResult& taskResult, ArgsT&&... args)
{
  const IArray::ArrayType arrayType = destArray.getArrayType();
  DataType dataType = DataType::int32;
  if(arrayType == IArray::ArrayType::NeighborListArray)
  {
    dataType = dynamic_cast<INeighborList&>(destArray).getDataType();
  }
  if(arrayType == IArray::ArrayType::DataArray)
  {
    dataType = dynamic_cast<IDataArray&>(destArray).getDataType();
    if(dataType == DataType::boolean)
    {
      RunBoolMapRectToImage(destArray, taskResult, std::forward<ArgsT>(args)...);
      return;
    }
  }

  ExecuteParallelFunction<MapRectGridDataToImageData, NoBooleanType>(dataType, std::forward<ParallelRunnerT>(runner), destArray, taskResult, std::forward<ArgsT>(args)...);
}

} // namespace copy_from_array

/**
 * @namespace TransferGeometryElementData
 * @brief Contains geometry element-data transfer utilities.
 */
namespace transfer_geometry_element_data
{
/**
 * @class CopyCellDataArray
 * @brief Copies selected source cells to a destination array.
 * @tparam T Array value type.
 */
template <typename T>
class CopyCellDataArray
{
public:
  /**
   * @brief Creates a cell-data copy operation.
   * @param oldCellArray Source array.
   * @param newCellArray Destination array.
   * @param newEdgesIndex Source index for each destination tuple.
   * @param shouldCancel Cancellation flag shared with transferElementData().
   * @pre Referenced arrays, index map, and cancellation flag outlive this operation.
   * @throws std::bad_cast If either array is not DataArray<T>.
   */
  CopyCellDataArray(const IDataArray& oldCellArray, IDataArray& newCellArray, const std::vector<usize>& newEdgesIndex, const std::atomic_bool& shouldCancel)
  : m_OldCellArray(dynamic_cast<const DataArray<T>&>(oldCellArray))
  , m_NewCellArray(dynamic_cast<DataArray<T>&>(newCellArray))
  , m_NewEdgesIndex(newEdgesIndex)
  , m_ShouldCancel(shouldCancel)
  {
  }

  /**
   * @brief Destroys the cell-data copy operation.
   */
  ~CopyCellDataArray() = default;

  /**
   * @brief Copies the cell-data copy operation.
   * @param other Cell-data copy operation to copy.
   */
  CopyCellDataArray(const CopyCellDataArray& other) = default;

  /**
   * @brief Moves the cell-data copy operation.
   * @param other Cell-data copy operation to move.
   */
  CopyCellDataArray(CopyCellDataArray&& other) noexcept = default;
  CopyCellDataArray& operator=(const CopyCellDataArray&) = delete;
  CopyCellDataArray& operator=(CopyCellDataArray&&) noexcept = delete;

  /**
   * @brief Copies selected cell values.
   *
   * transferElementData() checks cancellation before it schedules each array.
   * This operation does not check cancellation after it starts.
   */
  void operator()() const
  {
    usize numComps = m_OldCellArray.getNumberOfComponents();
    const auto& oldCellData = m_OldCellArray.getDataStoreRef();

    auto& dataStore = m_NewCellArray.getDataStoreRef();
    std::fill(dataStore.begin(), dataStore.end(), static_cast<T>(-1));

    uint64 destTupleIndex = 0;
    for(const auto& srcIndex : m_NewEdgesIndex)
    {
      for(usize compIndex = 0; compIndex < numComps; compIndex++)
      {
        dataStore.setValue(destTupleIndex * numComps + compIndex, oldCellData.getValue(srcIndex * numComps + compIndex));
      }
      destTupleIndex++;
    }
  }

private:
  const DataArray<T>& m_OldCellArray;
  DataArray<T>& m_NewCellArray;
  const std::vector<usize>& m_NewEdgesIndex;
  const std::atomic_bool& m_ShouldCancel;
};

/**
 * @brief Transfers selected element arrays to a destination AttributeMatrix.
 * @param m_DataStructure Data structure that owns the arrays.
 * @param destCellDataAM Destination AttributeMatrix.
 * @param sourceDataPaths Source array paths.
 * @param newEdgesIndexList Destination-to-source index map.
 * @param m_ShouldCancel Cancellation flag.
 * @param m_MessageHandler Receives progress messages.
 *
 * The routine checks cancellation before it schedules each source array.
 */
SIMPLNX_EXPORT void TransferElementData(DataStructure& m_DataStructure, AttributeMatrix& destCellDataAM, const std::vector<DataPath>& sourceDataPaths, const std::vector<usize>& newEdgesIndexList,
                                        const std::atomic_bool& m_ShouldCancel, const IFilter::MessageHandler& m_MessageHandler);

/**
 * @brief Declares selected arrays with the tuple shape of their destination matrix.
 * @param dataStructure Data structure that owns source arrays.
 * @param destinationShape Final or execution-dependent tuple shape of the reduced elements.
 * @param selectedArrayPaths Selected source array paths.
 * @param reducedGeometryPathAttrMatPath Destination AttributeMatrix path.
 * @param resultOutputActions Receives created actions.
 */
SIMPLNX_EXPORT void CreateDataArrayActions(const DataStructure& dataStructure, const TupleShapeType& destinationShape, const MultiArraySelectionParameter::ValueType& selectedArrayPaths,
                                           const DataPath& reducedGeometryPathAttrMatPath, Result<OutputActions>& resultOutputActions);

/**
 * @brief Creates actions for selected data arrays.
 * @param dataStructure Data structure that owns source arrays.
 * @param sourceAttrMatPtr Source AttributeMatrix.
 * @param selectedArrayPaths Selected source array paths.
 * @param reducedGeometryPathAttrMatPath Destination AttributeMatrix path.
 * @param resultOutputActions Receives created actions.
 * @pre sourceAttrMatPtr is not null.
 */
SIMPLNX_EXPORT void CreateDataArrayActions(const DataStructure& dataStructure, const AttributeMatrix* sourceAttrMatPtr, const MultiArraySelectionParameter::ValueType& selectedArrayPaths,
                                           const DataPath& reducedGeometryPathAttrMatPath, Result<OutputActions>& resultOutputActions);
} // namespace transfer_geometry_element_data
} // namespace nx::core
