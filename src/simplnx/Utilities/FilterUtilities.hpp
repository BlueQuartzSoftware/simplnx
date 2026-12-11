#pragma once

#include "ParallelAlgorithmUtilities.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/StringLiteralFormatting.hpp"
#include "simplnx/Common/TypeTraits.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/Output.hpp"
#include "simplnx/simplnx_export.hpp"

#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace nx::core
{
template <template <class> class ClassT, class ArrayTypeOptions = ArrayUseAllTypesType, class... ArgsT>
auto RunTemplateClass(DataType dataType, ArgsT&&... args)
{
  if constexpr(ArrayTypeOptions::k_UsingBoolean)
  {
    if(dataType == DataType::boolean)
    {
      return ClassT<bool>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt8)
  {
    if(dataType == DataType::int8)
    {
      return ClassT<int8>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt16)
  {
    if(dataType == DataType::int16)
    {
      return ClassT<int16>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt32)
  {
    if(dataType == DataType::int32)
    {
      return ClassT<int32>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt64)
  {
    if(dataType == DataType::int64)
    {
      return ClassT<int64>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt8)
  {
    if(dataType == DataType::uint8)
    {
      return ClassT<uint8>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt16)
  {
    if(dataType == DataType::uint16)
    {
      return ClassT<uint16>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt32)
  {
    if(dataType == DataType::uint32)
    {
      return ClassT<uint32>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt64)
  {
    if(dataType == DataType::uint64)
    {
      return ClassT<uint64>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingFloat32)
  {
    if(dataType == DataType::float32)
    {
      return ClassT<float32>(std::forward<ArgsT>(args)...)();
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingFloat64)
  {
    if(dataType == DataType::float64)
    {
      return ClassT<float64>(std::forward<ArgsT>(args)...)();
    }
  }
  throw std::runtime_error(fmt::format("FilterUtilities::RunTemplateClass<> Error: dataType did not match any known type. DataType was {}", DataTypeToString(dataType)));
}

/**
 * @brief
 * @tparam FuncT
 * @tparam ArgsT
 * @param func
 * @param dataType
 * @param args
 * @return
 */
template <class FuncT, class... ArgsT>
auto ExecuteDataFunction(FuncT&& func, DataType dataType, ArgsT&&... args)
{
  switch(dataType)
  {
  case DataType::boolean: {
    return std::forward<FuncT>(func).template operator()<bool>(std::forward<ArgsT>(args)...);
  }
  case DataType::int8: {
    return std::forward<FuncT>(func).template operator()<int8>(std::forward<ArgsT>(args)...);
  }
  case DataType::int16: {
    return std::forward<FuncT>(func).template operator()<int16>(std::forward<ArgsT>(args)...);
  }
  case DataType::int32: {
    return std::forward<FuncT>(func).template operator()<int32>(std::forward<ArgsT>(args)...);
  }
  case DataType::int64: {
    return std::forward<FuncT>(func).template operator()<int64>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint8: {
    return std::forward<FuncT>(func).template operator()<uint8>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint16: {
    return std::forward<FuncT>(func).template operator()<uint16>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint32: {
    return std::forward<FuncT>(func).template operator()<uint32>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint64: {
    return std::forward<FuncT>(func).template operator()<uint64>(std::forward<ArgsT>(args)...);
  }
  case DataType::float32: {
    return std::forward<FuncT>(func).template operator()<float32>(std::forward<ArgsT>(args)...);
  }
  case DataType::float64: {
    return std::forward<FuncT>(func).template operator()<float64>(std::forward<ArgsT>(args)...);
  }
  default: {
    throw std::runtime_error("nx::core::ExecuteDataFunction<...>(FuncT&& func, DataType dataType, ArgsT&&... args). Error: Invalid DataType");
  }
  }
}

/**
 * @brief Will execute a function depending on the type of data. This version does not handle booleans
 * @tparam FuncT
 * @tparam ArgsT
 * @param func
 * @param dataType
 * @param args
 * @return
 */
template <class FuncT, class... ArgsT>
auto ExecuteDataFunctionNoBool(FuncT&& func, DataType dataType, ArgsT&&... args)
{
  switch(dataType)
  {
  case DataType::int8: {
    return std::forward<FuncT>(func).template operator()<int8>(std::forward<ArgsT>(args)...);
  }
  case DataType::int16: {
    return std::forward<FuncT>(func).template operator()<int16>(std::forward<ArgsT>(args)...);
  }
  case DataType::int32: {
    return std::forward<FuncT>(func).template operator()<int32>(std::forward<ArgsT>(args)...);
  }
  case DataType::int64: {
    return std::forward<FuncT>(func).template operator()<int64>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint8: {
    return std::forward<FuncT>(func).template operator()<uint8>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint16: {
    return std::forward<FuncT>(func).template operator()<uint16>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint32: {
    return std::forward<FuncT>(func).template operator()<uint32>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint64: {
    return std::forward<FuncT>(func).template operator()<uint64>(std::forward<ArgsT>(args)...);
  }
  case DataType::float32: {
    return std::forward<FuncT>(func).template operator()<float32>(std::forward<ArgsT>(args)...);
  }
  case DataType::float64: {
    return std::forward<FuncT>(func).template operator()<float64>(std::forward<ArgsT>(args)...);
  }
  default: {
    throw std::runtime_error("nx::core::ExecuteDataFunctionNoBool<...>(FuncT&& func, DataType dataType, ArgsT&&... args). Error: Invalid DataType");
  }
  }
}

/**
 * @brief Will execute a function depending on the type of data. This version does not handle booleans
 * @tparam FuncT
 * @tparam ArgsT
 * @param func
 * @param dataType
 * @param args
 * @return
 */
template <class FuncT, class... ArgsT>
auto ExecuteDataFunctionIntType(FuncT&& func, DataType dataType, ArgsT&&... args)
{
  switch(dataType)
  {
  case DataType::int8: {
    return std::forward<FuncT>(func).template operator()<int8>(std::forward<ArgsT>(args)...);
  }
  case DataType::int16: {
    return std::forward<FuncT>(func).template operator()<int16>(std::forward<ArgsT>(args)...);
  }
  case DataType::int32: {
    return std::forward<FuncT>(func).template operator()<int32>(std::forward<ArgsT>(args)...);
  }
  case DataType::int64: {
    return std::forward<FuncT>(func).template operator()<int64>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint8: {
    return std::forward<FuncT>(func).template operator()<uint8>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint16: {
    return std::forward<FuncT>(func).template operator()<uint16>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint32: {
    return std::forward<FuncT>(func).template operator()<uint32>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint64: {
    return std::forward<FuncT>(func).template operator()<uint64>(std::forward<ArgsT>(args)...);
  }
  default: {
    throw std::runtime_error("nx::core::ExecuteDataFunctionIntType<...>(FuncT&& func, DataType dataType, ArgsT&&... args). Error: Invalid DataType");
  }
  }
}

/**
 *
 * @tparam FuncT
 * @tparam ArgsT
 * @param func
 * @param dataType
 * @param args
 * @return
 */
template <class FuncT, class... ArgsT>
auto ExecuteNeighborFunction(FuncT&& func, DataType dataType, ArgsT&&... args)
{
  switch(dataType)
  {
  case DataType::int8: {
    return std::forward<FuncT>(func).template operator()<int8>(std::forward<ArgsT>(args)...);
  }
  case DataType::int16: {
    return std::forward<FuncT>(func).template operator()<int16>(std::forward<ArgsT>(args)...);
  }
  case DataType::int32: {
    return std::forward<FuncT>(func).template operator()<int32>(std::forward<ArgsT>(args)...);
  }
  case DataType::int64: {
    return std::forward<FuncT>(func).template operator()<int64>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint8: {
    return std::forward<FuncT>(func).template operator()<uint8>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint16: {
    return std::forward<FuncT>(func).template operator()<uint16>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint32: {
    return std::forward<FuncT>(func).template operator()<uint32>(std::forward<ArgsT>(args)...);
  }
  case DataType::uint64: {
    return std::forward<FuncT>(func).template operator()<uint64>(std::forward<ArgsT>(args)...);
  }
  case DataType::float32: {
    return std::forward<FuncT>(func).template operator()<float32>(std::forward<ArgsT>(args)...);
  }
  case DataType::float64: {
    return std::forward<FuncT>(func).template operator()<float64>(std::forward<ArgsT>(args)...);
  }
  case DataType::boolean: {
    throw std::runtime_error("Cannot create a NeighborList of booleans.");
  }
  default: {
    throw std::runtime_error("nx::core::ExecuteNeighborFunction<...>(FuncT&& func, DataType dataType, ArgsT&&... args). Error: Invalid DataType");
  }
  }
}

/**
 * @brief Creates all intermediate directories for a given path.
 * @param outputPath The path that gets created.
 * @return Valid result when the path exists or creation succeeds, or an error if inspection or creation fails.
 */
SIMPLNX_EXPORT Result<> CreateOutputDirectories(const std::filesystem::path& outputPath);

/**
 * @brief Creates a delimiters vector from the given delimiters booleans
 * @return
 */
SIMPLNX_EXPORT std::vector<char> CreateDelimitersVector(bool tabAsDelimiter, bool semicolonAsDelimiter, bool commaAsDelimiter, bool spaceAsDelimiter);

/**
 * @brief This will create DataModifiedActions for each child of the parent path given
 * @param dataStructure The DataStructure object
 * @param modifiedActions The std::vector<> of DataModifiedAction
 * @param parentPath The parent path
 * @param ignoredDataPaths And specific DataPath to ignore.
 */
SIMPLNX_EXPORT void AppendDataObjectModifications(const DataStructure& dataStructure, std::vector<DataObjectModification>& modifiedActions, const DataPath& parentPath,
                                                  const std::vector<DataPath>& ignoredDataPaths);

/**
 * @brief This will append a DataModifiedAction to the DataPath given
 * @param dataStructure The DataStructure object
 * @param resultOutputActions The nx::core::Result<OutputActions> object to append the action into.
 * @param targetDataPath The DataPath to apply the Modification action
 */
SIMPLNX_EXPORT void MarkDataPathModified(const DataStructure& dataStructure, nx::core::Result<OutputActions>& resultOutputActions, const DataPath& targetDataPath);

/**
 * @brief This will create warnings about the removal of NeighborLists
 * @param dataStructure The DataStructure object
 * @param featureIdsPath The DataPath to the "FeatureIds" Array
 * @param numNeighborsPath The DataPath to the "NumberNeighbors" Array
 * @param resultOutputActions Reference to the OutputActions that needs to be updated.
 */
SIMPLNX_EXPORT IFilter::PreflightResult NeighborListRemovalPreflightCode(const DataStructure& dataStructure, const DataPath& featureIdsPath, const DataPath& numNeighborsPath,
                                                                         nx::core::Result<OutputActions>& resultOutputActions);

/**
 * @brief Appends a "Stale Arrays" preflight value for IDataArray children of the Feature Attribute Matrix.
 * If the path is not an AttributeMatrix or contains no IDataArray children, no value is appended.
 * NeighborLists and StringArrays are excluded.
 * @param dataStructure The DataStructure that contains the feature arrays.
 * @param featureAttributeMatrixPath The path to the Feature Attribute Matrix that the filter compacts.
 * @param featureIdsPath The path to the FeatureIds array that the filter modifies.
 * @param preflightUpdatedValues The preflight values to append to.
 */
SIMPLNX_EXPORT void AppendStaleFeatureArraysPreflightValue(const DataStructure& dataStructure, const DataPath& featureAttributeMatrixPath, const DataPath& featureIdsPath,
                                                           std::vector<IFilter::PreflightValue>& preflightUpdatedValues);

/**
 * @brief Appends one warning if the operation copies or keeps any Attribute Matrix unchanged.
 * @param dataStructure The source DataStructure.
 * @param childPaths The source paths of the copied or retained children, including roots of copied or retained groups.
 * @param excludedPaths Paths to the element matrices and any Feature Attribute Matrix that is cleared. All links to each object are excluded by ID.
 * @param outputGeometry A short description such as "cropped geometry".
 * @param resultOutputActions The preflight result that receives the warning.
 * @param keptInPlace True if the operation keeps the matrices in the source geometry.
 */
SIMPLNX_EXPORT void AppendUnchangedAttributeMatricesWarning(const DataStructure& dataStructure, const std::vector<DataPath>& childPaths, const std::vector<DataPath>& excludedPaths,
                                                            std::string_view outputGeometry, Result<OutputActions>& resultOutputActions, bool keptInPlace = false);

} // namespace nx::core
