#pragma once

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <memory>
#include <type_traits>
#include <vector>

namespace nx::core::feature_removal_test
{
constexpr usize k_Dim = 200;
constexpr usize k_SliceTuples = k_Dim * k_Dim;
constexpr usize k_TotalTuples = k_SliceTuples * k_Dim;
constexpr usize k_ValueComponents = 3;

inline const std::string k_GeomName = "Feature Removal Benchmark";
inline const std::string k_CellDataName = "Cell Data";
inline const std::string k_FeatureDataName = "Feature Data";
inline const DataPath k_GeomPath({k_GeomName});
inline const DataPath k_CellDataPath = k_GeomPath.createChildPath(k_CellDataName);
inline const DataPath k_FeatureDataPath = k_GeomPath.createChildPath(k_FeatureDataName);
inline const DataPath k_FeatureIdsPath = k_CellDataPath.createChildPath("FeatureIds");
inline const DataPath k_CellValuesPath = k_CellDataPath.createChildPath("CellValues");
inline const DataPath k_NumCellsPath = k_FeatureDataPath.createChildPath("NumCells");
inline const DataPath k_NumNeighborsPath = k_FeatureDataPath.createChildPath("NumNeighbors");
inline const DataPath k_FeatureMarkerPath = k_FeatureDataPath.createChildPath("FeatureMarker");

template <typename T>
DataArray<T>& CreateArray(DataStructure& dataStructure, const DataPath& path, const ShapeType& tupleShape, const ShapeType& componentShape, DataObject::IdType parentId)
{
  auto store = data_store_utilities::CreateDataStore<T>(dataStructure, path, tupleShape, componentShape);
  return *DataArray<T>::Create(dataStructure, path.getTargetName(), std::move(store), parentId);
}

inline void BuildInput(DataStructure& dataStructure)
{
  const ShapeType cellShape = {k_Dim, k_Dim, k_Dim};

  auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_GeomName);
  imageGeomPtr->setDimensions({k_Dim, k_Dim, k_Dim});
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellDataName, TupleShapeType::FromStorage(cellShape), imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, k_FeatureDataName, TupleShapeType({3}), imageGeomPtr->getId());

  auto& featureIds = CreateArray<int32>(dataStructure, k_FeatureIdsPath, cellShape, {1}, cellDataPtr->getId());
  auto& cellValues = CreateArray<float32>(dataStructure, k_CellValuesPath, cellShape, {k_ValueComponents}, cellDataPtr->getId());
  auto& numCells = CreateArray<int32>(dataStructure, k_NumCellsPath, {3}, {1}, featureDataPtr->getId());
  auto& numNeighbors = CreateArray<int32>(dataStructure, k_NumNeighborsPath, {3}, {1}, featureDataPtr->getId());
  auto& featureMarker = CreateArray<int32>(dataStructure, k_FeatureMarkerPath, {3}, {1}, featureDataPtr->getId());

  std::vector<int32> featureIdSlice(k_SliceTuples);
  std::vector<float32> valueSlice(k_SliceTuples * k_ValueComponents);
  for(usize z = 0; z < k_Dim; z++)
  {
    for(usize y = 0; y < k_Dim; y++)
    {
      for(usize x = 0; x < k_Dim; x++)
      {
        const usize inSlice = y * k_Dim + x;
        const usize globalIndex = z * k_SliceTuples + inSlice;
        featureIdSlice[inSlice] = (x % 2 == 0) ? 1 : 2;
        valueSlice[inSlice * k_ValueComponents] = static_cast<float32>(globalIndex % 1024);
        valueSlice[inSlice * k_ValueComponents + 1] = static_cast<float32>(x + 2 * y);
        valueSlice[inSlice * k_ValueComponents + 2] = static_cast<float32>(3 * z + y);
      }
    }

    auto featureIdsWriteResult = featureIds.getDataStoreRef().copyFromBuffer(z * k_SliceTuples, nonstd::span<const int32>(featureIdSlice.data(), featureIdSlice.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(featureIdsWriteResult);
    auto cellValuesWriteResult = cellValues.getDataStoreRef().copyFromBuffer(z * k_SliceTuples * k_ValueComponents, nonstd::span<const float32>(valueSlice.data(), valueSlice.size()));
    SIMPLNX_RESULT_REQUIRE_VALID(cellValuesWriteResult);
  }

  const std::array<int32, 3> numCellValues = {0, static_cast<int32>(k_TotalTuples / 2), 1};
  const std::array<int32, 3> neighborValues = {0, 6, 0};
  const std::array<int32, 3> markerValues = {0, 111, 222};
  auto numCellsWriteResult = numCells.getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(numCellValues.data(), numCellValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(numCellsWriteResult);
  auto numNeighborsWriteResult = numNeighbors.getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(neighborValues.data(), neighborValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(numNeighborsWriteResult);
  auto featureMarkerWriteResult = featureMarker.getDataStoreRef().copyFromBuffer(0, nonstd::span<const int32>(markerValues.data(), markerValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(featureMarkerWriteResult);
}

template <typename T>
uint64 HashStore(const AbstractDataStore<T>& store)
{
  constexpr uint64 k_OffsetBasis = 1469598103934665603ULL;
  constexpr uint64 k_Prime = 1099511628211ULL;
  constexpr usize k_ChunkElements = k_SliceTuples * (std::is_same_v<T, float32> ? k_ValueComponents : 1);
  std::vector<T> buffer(k_ChunkElements);
  uint64 hash = k_OffsetBasis;
  for(usize offset = 0; offset < store.getSize(); offset += buffer.size())
  {
    const usize count = std::min(buffer.size(), store.getSize() - offset);
    auto storeReadResult = store.copyIntoBuffer(offset, nonstd::span<T>(buffer.data(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(storeReadResult);
    for(usize index = 0; index < count; index++)
    {
      uint32 bits = 0;
      if constexpr(std::is_same_v<T, float32>)
      {
        bits = std::bit_cast<uint32>(buffer[index]);
      }
      else
      {
        bits = static_cast<uint32>(buffer[index]);
      }
      hash ^= bits;
      hash *= k_Prime;
    }
  }
  return hash;
}

template <typename T>
concept FeatureValue = std::is_same_v<T, int32> || std::is_same_v<T, bool>;

namespace strict_feature_ids
{
inline const DataPath k_GeometryPath({"Strict Geometry"});
inline const DataPath k_CellPath = k_GeometryPath.createChildPath("Cells");
inline const DataPath k_FeatureValuesPath = k_GeometryPath.createChildPath("Features").createChildPath("Feature Values");
inline const DataPath k_OtherValuesPath = k_GeometryPath.createChildPath("Other Cells").createChildPath("Other Values");

struct ParentIds
{
  DataObject::IdType cells;
  DataObject::IdType elsewhere;
};

template <FeatureValue T>
ParentIds BuildInput(DataStructure& dataStructure);
void CheckPreflight(const IFilter::PreflightResult& result, int32 expectedCode, const DataPath& offendingPath);
} // namespace strict_feature_ids

namespace shared_cell_paths
{
inline const DataPath k_GeometryPath({"Alias Geometry"});
inline const DataPath k_CellPath = k_GeometryPath.createChildPath("Cells");
inline const DataPath k_AliasCellPath({"Earlier Parent", "Cells"});
inline const DataPath k_FeatureValuesPath = k_GeometryPath.createChildPath("Features").createChildPath("Feature Values");

template <FeatureValue T>
void BuildInput(DataStructure& dataStructure, const std::array<T, 3>& featureValues);
void CheckCompaction(const DataStructure& dataStructure);
void CheckIgnoredValues(const DataStructure& dataStructure);
/** @brief Checks separate input and output shapes for a feature reduction through aliased paths. */
void CheckCompactionPreview(const DataStructure& input, const IFilter::PreflightResult& preflight);
} // namespace shared_cell_paths

std::string GetStaleArrayReport(const IFilter::PreflightResult& result, usize expectedCount = 1);
std::vector<int32> ReadInt32(const DataStructure& dataStructure, const DataPath& path);
bool HasWarningCode(const std::vector<Warning>& warnings, int32 code);
} // namespace nx::core::feature_removal_test
