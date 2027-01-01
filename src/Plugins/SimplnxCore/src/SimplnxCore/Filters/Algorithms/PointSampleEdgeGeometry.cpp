#include "PointSampleEdgeGeometry.hpp"

#include <algorithm>

#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/DataStructure/Geometry/EdgeGeom.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/ParallelAlgorithmUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/SIMPLConversion.hpp"
#include <cmath>
#include <limits>

using namespace nx::core;

namespace
{
constexpr nx::core::int32 k_TotalSampleCountTooLarge = -86125;
constexpr nx::core::int32 k_InvalidSampleCount = -86220;
constexpr nx::core::int32 k_SampleIndexCountTooLarge = -86221;
constexpr nx::core::int32 k_SampleValueCountTooLarge = -86222;
constexpr nx::core::int32 k_SampleByteCountTooLarge = -86223;
constexpr nx::core::int32 k_SampleCountRepresentation = -86124;

template <typename T>
class CopyEdgeDataToVertexData
{
public:
  using StoreType = AbstractDataStore<T>;

  CopyEdgeDataToVertexData(const IDataArray* selectedEdgeArray, IDataArray* createdVertexArray, const UInt64AbstractDataStoreType& vertexEdgeIds, const std::atomic_bool& shouldCancel)
  : m_SelectedEdgeDataStore(selectedEdgeArray->template getIDataStoreRefAs<StoreType>())
  , m_CreatedVertexDataStore(createdVertexArray->template getIDataStoreRefAs<StoreType>())
  , m_VertexEdgeDataStore(vertexEdgeIds)
  , m_ShouldCancel(shouldCancel)
  {
  }

  void operator()(const Range& range) const
  {
    const usize numComps = m_SelectedEdgeDataStore.getNumberOfComponents();

    for(usize vertIdx = range.min(); vertIdx < range.max(); ++vertIdx)
    {
      if(m_ShouldCancel)
      {
        return;
      }

      const usize edgeTupleIdx = m_VertexEdgeDataStore[vertIdx];
      for(usize compIdx = 0; compIdx < numComps; compIdx++)
      {
        m_CreatedVertexDataStore.setComponent(vertIdx, compIdx, m_SelectedEdgeDataStore[edgeTupleIdx * numComps + compIdx]);
      }
    }
  }

private:
  const StoreType& m_SelectedEdgeDataStore;
  StoreType& m_CreatedVertexDataStore;
  const UInt64AbstractDataStoreType& m_VertexEdgeDataStore;
  const std::atomic_bool& m_ShouldCancel;
};

Result<std::tuple<float32, float32, float32, float32>> ComputeEdgeVector(const Float32ArrayType& edgeVertices, const UInt64ArrayType& edges, int64 edgeIndex)
{
  const usize endpoint1 = edges[2 * edgeIndex];
  const usize endpoint2 = edges[2 * edgeIndex + 1];
  float32 dx = edgeVertices[3 * endpoint2] - edgeVertices[3 * endpoint1];
  float32 dy = edgeVertices[3 * endpoint2 + 1] - edgeVertices[3 * endpoint1 + 1];
  float32 dz = edgeVertices[3 * endpoint2 + 2] - edgeVertices[3 * endpoint1 + 2];
  float32 dist = dx * dx + dy * dy + dz * dz;
  if(dist == 0.0f)
  {
    return MakeErrorResult<std::tuple<float32, float32, float32, float32>>(-14, "Unable to compute edge vector: euclidean distance is 0.");
  }
  dist = std::sqrt(dist);
  return {std::make_tuple(dx, dy, dz, dist)};
}

Result<usize> ComputeCheckedSampleCount(float32 distance, float32 spacing)
{
  const float32 quotient = distance / spacing;
  if(!std::isfinite(quotient) || quotient < 0)
  {
    return MakeErrorResult<usize>(k_InvalidSampleCount, fmt::format("Sampling Spacing {} and edge length {} give an invalid sample count ({}). Check the edge length or increase Sampling Spacing.",
                                                                    spacing, distance, quotient));
  }
  if(static_cast<float64>(quotient) >= std::numeric_limits<int32>::max())
  {
    return MakeErrorResult<usize>(k_SampleCountRepresentation,
                                  fmt::format("Sampling Spacing {} and edge length {} give too many samples on one edge ({}). Increase Sampling Spacing.", spacing, distance, quotient));
  }
  // Each subdivision contributes one midpoint. An edge exactly as long as the target spacing gets two samples.
  return {static_cast<usize>(quotient) + 1};
}

Result<usize> CountSamplesForEdge(const Float32ArrayType& edgeVertices, const UInt64ArrayType& edges, int64 edgeIndex, float32 samplingRes)
{
  auto result = ComputeEdgeVector(edgeVertices, edges, edgeIndex);
  if(result.invalid())
  {
    return ConvertResultTo<usize>(std::move(ConvertResult(std::move(result))), {});
  }
  auto [dx, dy, dz, dist] = result.value();
  return ComputeCheckedSampleCount(dist, samplingRes);
}

[[nodiscard]] Result<> SampleEdge(int64 sourceEdgeId, const Float32ArrayType& edgeVertices, UInt64ArrayType& edges, float32 samplingRes, Float32ArrayType& vertices,
                                  UInt64ArrayType* pointEdgeIdsArrayPtr, Float32ArrayType* cumulativeSampleDistArrayPtr, int64& outputVertexIndex)
{
  auto result = ComputeEdgeVector(edgeVertices, edges, sourceEdgeId);
  if(result.invalid())
  {
    return ConvertResult(std::move(result));
  }
  auto [dx, dy, dz, dist] = result.value();
  auto countResult = ComputeCheckedSampleCount(dist, samplingRes);
  if(countResult.invalid())
  {
    return ConvertResult(std::move(countResult));
  }
  const auto sampleCount = static_cast<int32>(countResult.value());
  const float32 step = dist / static_cast<float32>(sampleCount);

  const float32 delX = step * dx / dist;
  const float32 delY = step * dy / dist;
  const float32 delZ = step * dz / dist;
  const float32 halfDelX = delX * 0.5f;
  const float32 halfDelY = delY * 0.5f;
  const float32 halfDelZ = delZ * 0.5f;
  const auto endpoint1 = edges[2 * sourceEdgeId];
  const float32 startX = edgeVertices[3 * endpoint1] + halfDelX;
  const float32 startY = edgeVertices[3 * endpoint1 + 1] + halfDelY;
  const float32 startZ = edgeVertices[3 * endpoint1 + 2] + halfDelZ;

  for(int32 j = 0; j < sampleCount; ++j)
  {
    vertices[3 * outputVertexIndex] = startX + delX * static_cast<float32>(j);
    vertices[3 * outputVertexIndex + 1] = startY + delY * static_cast<float32>(j);
    vertices[3 * outputVertexIndex + 2] = startZ + delZ * static_cast<float32>(j);

    if(pointEdgeIdsArrayPtr != nullptr)
    {
      pointEdgeIdsArrayPtr->setValue(outputVertexIndex, sourceEdgeId);
    }
    if(cumulativeSampleDistArrayPtr != nullptr)
    {
      // Samples lie at subdivision centers, so distance includes the first half subdivision.
      cumulativeSampleDistArrayPtr->setValue(outputVertexIndex, step * (static_cast<float32>(j) + 0.5f));
    }
    ++outputVertexIndex;
  }

  return {};
}
} // namespace

// -----------------------------------------------------------------------------
PointSampleEdgeGeometry::PointSampleEdgeGeometry(DataStructure& dataStructure, PointSampleEdgeGeometryInputValues* inputValues, const IFilter::MessageHandler& msgHandler,
                                                 const std::atomic_bool& shouldCancel)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> PointSampleEdgeGeometry::operator()()
{
  auto& edgeGeom = m_DataStructure.getDataRefAs<EdgeGeom>(m_InputValues->scan_vector_geometry_path);
  std::vector<DataObject::IdType> required = {edgeGeom.getVerticesRef().getId(), edgeGeom.getEdgesRef().getId()};
  for(const auto& path : m_InputValues->p_selected_data_array_paths)
  {
    required.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(required);
  if(resolved.invalid())
  {
    return resolved;
  }
  const auto numEdges = edgeGeom.getNumberOfEdges();
  if(numEdges == 0)
  {
    constexpr int32 k_EmptyEdgeGeometry = -86224;
    return MakeErrorResult(k_EmptyEdgeGeometry, fmt::format("Edge Geometry '{}' has 0 edges. Check the filter that creates this geometry.", m_InputValues->scan_vector_geometry_path.toString()));
  }

  auto& vertexGeom = m_DataStructure.getDataRefAs<VertexGeom>(m_InputValues->sampled_vertex_geometry_path);

  // --- Step 1: Count how many total sample points to generate ---
  m_MessageHandler.sendInfoMessage("Computing total sampling points...");
  usize numVertices = 0;

  auto& edgeVertices = edgeGeom.getVerticesRef();
  auto& edges = edgeGeom.getEdgesRef();

  for(int64 i = 0; i < numEdges; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    auto result = CountSamplesForEdge(edgeVertices, edges, i, m_InputValues->scan_vector_sampling_res);
    if(result.invalid())
    {
      return ConvertResult(std::move(result));
    }
    auto addition = detail::AddSampleCounts(numVertices, result.value());
    if(addition.invalid())
    {
      return ConvertResult(std::move(addition));
    }
    numVertices = addition.value();
  }

  m_MessageHandler.sendInfoMessage(fmt::format("Total sampling points: {}", numVertices));

  auto indexResult = detail::CheckSampleIndexCount(numVertices);
  if(indexResult.invalid())
  {
    return indexResult;
  }
  auto sizeResult = detail::CheckSampleArraySize(numVertices, 3, sizeof(float32), vertexGeom.getVerticesRef().getName());
  if(sizeResult.invalid())
  {
    return sizeResult;
  }
  sizeResult = detail::CheckSampleArraySize(numVertices, 1, sizeof(uint64), m_InputValues->edge_ids_array_name);
  if(sizeResult.invalid())
  {
    return sizeResult;
  }
  if(m_InputValues->calculate_cumulative_sample_distance)
  {
    sizeResult = detail::CheckSampleArraySize(numVertices, 1, sizeof(float32), m_InputValues->cumulative_sample_distance_array_name);
    if(sizeResult.invalid())
    {
      return sizeResult;
    }
  }
  for(const auto& path : m_InputValues->p_selected_data_array_paths)
  {
    const auto& array = m_DataStructure.getDataRefAs<IDataArray>(path);
    sizeResult = detail::CheckSampleArraySize(numVertices, array.getNumberOfComponents(), GetDataTypeSize(array.getDataType()), path.toString());
    if(sizeResult.invalid())
    {
      return sizeResult;
    }
  }

  // Resize the vertex geometry and the vertex attribute matrix
  auto& vertices = vertexGeom.getVerticesRef();
  Result<> resizeResult = vertices.resizeTuples({numVertices});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }
  auto& vertexAttrMatrix = vertexGeom.getVertexAttributeMatrixRef();
  resizeResult = vertexAttrMatrix.resizeTuples({numVertices});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  if(numVertices == 0)
  {
    return {};
  }

  DataPath vertexEdgeIdsDataPath = vertexGeom.getVertexAttributeMatrixDataPath().createChildPath(m_InputValues->edge_ids_array_name);
  auto* vertexEdgeIdsDataArrayPtr = m_DataStructure.getDataAs<UInt64ArrayType>(vertexEdgeIdsDataPath);

  auto& vertexEdgeIdsDataStore = vertexEdgeIdsDataArrayPtr->getDataStoreRef();

  Float32ArrayType* cumulativeSampleDistArrayPtr = nullptr;
  if(m_InputValues->calculate_cumulative_sample_distance)
  {
    cumulativeSampleDistArrayPtr = m_DataStructure.getDataAs<Float32ArrayType>(vertexGeom.getVertexAttributeMatrixDataPath().createChildPath(m_InputValues->cumulative_sample_distance_array_name));
  }

  // --- Step 2: Generate and write each sampled point ---
  m_MessageHandler.sendInfoMessage("Generating sampled points along edge geometry...");
  int64 outputVertexIndex = 0;
  for(int64 i = 0; i < numEdges; i++)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    Result<> sampleResult = SampleEdge(i, edgeVertices, edges, m_InputValues->scan_vector_sampling_res, vertices, vertexEdgeIdsDataArrayPtr, cumulativeSampleDistArrayPtr, outputVertexIndex);
    if(sampleResult.invalid())
    {
      return sampleResult;
    }
  }

  usize maxEdgeId = *std::ranges::max_element(vertexEdgeIdsDataStore);

  m_MessageHandler.sendInfoMessage("Copying Edge Data to Vertex Geometry...");
  const DataPath vertexAttrMatPath = vertexGeom.getVertexAttributeMatrixDataPath();
  for(const auto& selectedArrayPath : m_InputValues->p_selected_data_array_paths)
  {
    DataPath createdArrayPath = vertexAttrMatPath.createChildPath(selectedArrayPath.getTargetName());
    const auto* selectedEdgeArrayPtr = m_DataStructure.getDataAs<IDataArray>(selectedArrayPath);
    auto* createdVertexArrayPtr = m_DataStructure.getDataAs<IDataArray>(createdArrayPath);

    if(maxEdgeId >= RequireTupleCount(selectedEdgeArrayPtr->getNumberOfTuples()))
    {
      return MakeErrorResult(-45362, fmt::format("Generated Vertex Array '{}' has a maximum EdgeId value of {}. This is greater than the number of tuples ({}) in data array '{}'",
                                                 vertexEdgeIdsDataPath.toString(), maxEdgeId, RequireTupleCount(selectedEdgeArrayPtr->getNumberOfTuples()), selectedArrayPath.toString()));
    }

    m_MessageHandler.sendInfoMessage(fmt::format("Copying data into vertex array '{}'...", createdArrayPath.toString()));
    ParallelDataAlgorithm dataAlg;
    dataAlg.setRange(0, RequireTupleCount(createdVertexArrayPtr->getNumberOfTuples()));
    ExecuteParallelFunction<::CopyEdgeDataToVertexData>(selectedEdgeArrayPtr->getDataType(), dataAlg, selectedEdgeArrayPtr, createdVertexArrayPtr, vertexEdgeIdsDataStore, m_ShouldCancel);
  }

  return {};
}

// -----------------------------------------------------------------------------
Result<usize> nx::core::detail::AddSampleCounts(usize total, usize increment)
{
  if(increment > std::numeric_limits<usize>::max() - total)
  {
    return MakeErrorResult<usize>(k_TotalSampleCountTooLarge,
                                  fmt::format("The total sample count is too large ({} previous samples and {} on the next edge). Increase Sampling Spacing.", total, increment));
  }
  return {total + increment};
}

// -----------------------------------------------------------------------------
Result<> nx::core::detail::CheckSampleIndexCount(usize count)
{
  if(count > static_cast<uint64>(std::numeric_limits<int64>::max()))
  {
    return MakeErrorResult(k_SampleIndexCountTooLarge, fmt::format("The sample index count {} exceeds the maximum of {}. Increase Sampling Spacing.", count, std::numeric_limits<int64>::max()));
  }
  return {};
}

// -----------------------------------------------------------------------------
Result<> nx::core::detail::CheckSampleArraySize(usize tuples, usize components, usize elementBytes, std::string_view arrayName)
{
  if(components != 0 && tuples > std::numeric_limits<usize>::max() / components)
  {
    return MakeErrorResult(k_SampleValueCountTooLarge,
                           fmt::format("Array '{}' has too many sample values ({} samples with {} components each). Increase Sampling Spacing.", arrayName, tuples, components));
  }
  const usize values = tuples * components;
  if(elementBytes != 0 && values > std::numeric_limits<usize>::max() / elementBytes)
  {
    return MakeErrorResult(k_SampleByteCountTooLarge, fmt::format("Array '{}' is too large ({} sample values at {} bytes each). Increase Sampling Spacing.", arrayName, values, elementBytes));
  }
  return {};
}
