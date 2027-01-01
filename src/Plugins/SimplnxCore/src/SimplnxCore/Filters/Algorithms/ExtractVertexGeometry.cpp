#include "ExtractVertexGeometry.hpp"

#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/MaskCompareUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <memory>

using namespace nx::core;

namespace
{
// Limit each mask and included-array transfer to a fixed tuple count.
constexpr usize k_ChunkTuples = 65536;

/**
 * @struct MaskChunkFunctor
 * @brief Normalizes one Bool or UInt8 mask chunk to Boolean flags.
 *
 * Consumers re-read the mask instead of keeping a cell-sized flag array.
 */
struct MaskChunkFunctor
{
  /**
   * @brief Reads and normalizes one mask chunk.
   * @tparam T Specifies the mask value type.
   * @param maskIArray Supplies mask values.
   * @param chunkStart First mask tuple.
   * @param count Number of mask tuples.
   * @param outFlags Receives normalized flags.
   * @return The mask-store bulk-read result.
   */
  template <typename T>
  Result<> operator()(const IDataArray* maskIArray, usize chunkStart, usize count, nonstd::span<bool> outFlags)
  {
    const auto& maskStore = maskIArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    auto buffer = std::make_unique<T[]>(count);
    Result<> readResult = maskStore.copyIntoBuffer(chunkStart, nonstd::span<T>(buffer.get(), count));
    if(readResult.invalid())
    {
      return readResult;
    }
    for(usize i = 0; i < count; i++)
    {
      // Nonzero UInt8 values match MaskCompareUtilities mask semantics.
      outFlags[i] = static_cast<bool>(buffer[i]);
    }
    return {};
  }
};

/**
 * @struct CopyDataFunctor
 * @brief Compacts one included cell array into vertex tuple order.
 *
 * Source and output values use bounded bulk transfers. Masked copying re-reads each mask chunk.
 */
struct CopyDataFunctor
{
  /**
   * @brief Compacts one typed array.
   * @tparam T Specifies the array value type.
   * @param srcIArray Supplies source tuples.
   * @param destIArray Receives compacted tuples.
   * @param maskIArray Selects tuples, or null to copy all tuples.
   * @return The first source, mask, or destination store error.
   */
  template <typename T>
  Result<> operator()(const IDataArray* srcIArray, IDataArray* destIArray, const IDataArray* maskIArray)
  {
    const auto& srcStore = srcIArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    auto& destStore = destIArray->template getIDataStoreRefAs<AbstractDataStore<T>>();

    const usize numComps = srcStore.getNumberOfComponents();
    auto srcTuplesResult = ResolveTupleCount(srcStore.getNumberOfTuples(), "source");
    if(srcTuplesResult.invalid())
    {
      return ConvertResult(std::move(srcTuplesResult));
    }
    const usize srcTuples = srcTuplesResult.value();
    const usize chunkTuples = std::min(srcTuples, k_ChunkTuples);

    if(maskIArray == nullptr)
    {
      // Without a mask, source and destination tuple offsets are equal.
      auto buffer = std::make_unique<T[]>(chunkTuples * numComps);
      for(usize start = 0; start < srcTuples; start += k_ChunkTuples)
      {
        const usize count = std::min(k_ChunkTuples, srcTuples - start);
        Result<> ioResult = srcStore.copyIntoBuffer(start * numComps, nonstd::span<T>(buffer.get(), count * numComps));
        if(ioResult.invalid())
        {
          return ioResult;
        }
        ioResult = destStore.copyFromBuffer(start * numComps, nonstd::span<const T>(buffer.get(), count * numComps));
        if(ioResult.invalid())
        {
          return ioResult;
        }
      }
      return {};
    }

    // Compact selected tuples in source order and flush full output chunks.
    auto inBuffer = std::make_unique<T[]>(chunkTuples * numComps);
    auto outBuffer = std::make_unique<T[]>(chunkTuples * numComps);
    auto flagBuffer = std::make_unique<bool[]>(chunkTuples);
    usize outTuples = 0;
    usize destOffset = 0;

    auto flushOut = [&]() -> Result<> {
      if(outTuples == 0)
      {
        return {};
      }
      Result<> writeResult = destStore.copyFromBuffer(destOffset * numComps, nonstd::span<const T>(outBuffer.get(), outTuples * numComps));
      if(writeResult.invalid())
      {
        return writeResult;
      }
      destOffset += outTuples;
      outTuples = 0;
      return {};
    };

    for(usize chunkStart = 0; chunkStart < srcTuples; chunkStart += k_ChunkTuples)
    {
      const usize chunkCount = std::min(k_ChunkTuples, srcTuples - chunkStart);
      Result<> ioResult = ExecuteDataFunction(MaskChunkFunctor{}, maskIArray->getDataType(), maskIArray, chunkStart, chunkCount, nonstd::span<bool>(flagBuffer.get(), chunkCount));
      if(ioResult.invalid())
      {
        return ioResult;
      }
      ioResult = srcStore.copyIntoBuffer(chunkStart * numComps, nonstd::span<T>(inBuffer.get(), chunkCount * numComps));
      if(ioResult.invalid())
      {
        return ioResult;
      }

      for(usize i = 0; i < chunkCount; i++)
      {
        if(!flagBuffer[i])
        {
          continue;
        }
        const T* srcTuplePtr = inBuffer.get() + i * numComps;
        T* dstTuplePtr = outBuffer.get() + outTuples * numComps;
        std::copy(srcTuplePtr, srcTuplePtr + numComps, dstTuplePtr);
        outTuples++;
        if(outTuples == k_ChunkTuples)
        {
          ioResult = flushOut();
          if(ioResult.invalid())
          {
            return ioResult;
          }
        }
      }
    }
    return flushOut();
  }
};
} // namespace

// -----------------------------------------------------------------------------
ExtractVertexGeometry::ExtractVertexGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                             ExtractVertexGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& ExtractVertexGeometry::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> ExtractVertexGeometry::operator()()
{
  const auto& inputGeometry = m_DataStructure.getDataRefAs<IGridGeometry>(m_InputValues->input_geometry_path);
  auto& vertexGeometry = m_DataStructure.getDataRefAs<VertexGeom>(m_InputValues->vertex_geometry_path);

  SizeVec3Type dims = inputGeometry.getDimensions();
  const usize cellCount = std::accumulate(dims.begin(), dims.end(), static_cast<usize>(1), std::multiplies<>());
  usize totalCells = cellCount;
  usize vertexCount = cellCount;
  DataPath vertexAttributeMatrixDataPath = vertexGeometry.getVertexAttributeMatrixDataPath();

  DataPath maskArrayPath = m_InputValues->mask_array_path;
  // Resolve a mask that filter actions placed under the vertex AttributeMatrix.
  if(m_InputValues->use_mask && !m_DataStructure.containsData(m_InputValues->mask_array_path))
  {
    if(!m_InputValues->included_data_array_paths.empty() && m_InputValues->use_mask)
    {
      for(const auto& dataPath : m_InputValues->included_data_array_paths)
      {
        if(dataPath == m_InputValues->mask_array_path)
        {
          maskArrayPath = vertexAttributeMatrixDataPath.createChildPath(m_InputValues->mask_array_path.getTargetName());
        }
      }
    }
  }

  std::vector<DataObject::IdType> required;
  for(const auto& path : m_InputValues->included_data_array_paths)
  {
    required.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
  }
  if(m_InputValues->use_mask)
  {
    if(const auto* maskPtr = m_DataStructure.getDataAs<IDataArray>(maskArrayPath); maskPtr != nullptr)
    {
      required.push_back(maskPtr->getId());
    }
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(required);
  if(resolved.invalid())
  {
    return resolved;
  }
  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Preparing arrays for extraction..."));

  // Stream the mask for counting, coordinates, and each included array.
  // Repeated reads avoid a cell-sized keep bitmap.
  const IDataArray* maskIDataArrayPtr = nullptr;
  if(m_InputValues->use_mask)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    try
    {
      // Validate the mask path and type. Streaming does not use the returned adapter.
      mask_compare_utilities::InstantiateMaskCompare(m_DataStructure, maskArrayPath);
    } catch(const std::out_of_range&)
    {
      // Direct algorithm calls can bypass filter preflight.
      return MakeErrorResult(-53900, fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", maskArrayPath.toString()));
    }

    maskIDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(maskArrayPath);

    // Count selected tuples with one bounded flag chunk.
    const usize chunkTuples = std::min(totalCells, k_ChunkTuples);
    auto flagBuffer = std::make_unique<bool[]>(chunkTuples);
    vertexCount = 0;
    for(usize chunkStart = 0; chunkStart < totalCells; chunkStart += k_ChunkTuples)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      const usize count = std::min(k_ChunkTuples, totalCells - chunkStart);
      Result<> maskResult = ExecuteDataFunction(MaskChunkFunctor{}, maskIDataArrayPtr->getDataType(), maskIDataArrayPtr, chunkStart, count, nonstd::span<bool>(flagBuffer.get(), count));
      if(maskResult.invalid())
      {
        return maskResult;
      }
      for(usize i = 0; i < count; i++)
      {
        if(flagBuffer[i])
        {
          vertexCount++;
        }
      }
    }
    Result<> resizeResult = vertexGeometry.resizeVertexList(vertexCount);
    if(resizeResult.invalid())
    {
      return resizeResult;
    }
  }

  if(m_ShouldCancel)
  {
    return {};
  }

  // getCoordsf() derives each cell center from geometry metadata. Vertex
  // setTuple() writes follow selected source order. A mask requires another pass.
  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Generating vertex geometry"));

  IGeometry::SharedVertexListType& vertices = vertexGeometry.getVerticesRef();
  auto& verticesDataStore = vertices.getDataStoreRef();
  if(m_InputValues->use_mask)
  {
    const usize chunkTuples = std::min(totalCells, k_ChunkTuples);
    auto flagBuffer = std::make_unique<bool[]>(chunkTuples);
    usize vertIdx = 0;
    for(usize chunkStart = 0; chunkStart < totalCells; chunkStart += k_ChunkTuples)
    {
      if(m_ShouldCancel)
      {
        return {};
      }
      const usize count = std::min(k_ChunkTuples, totalCells - chunkStart);
      Result<> maskResult = ExecuteDataFunction(MaskChunkFunctor{}, maskIDataArrayPtr->getDataType(), maskIDataArrayPtr, chunkStart, count, nonstd::span<bool>(flagBuffer.get(), count));
      if(maskResult.invalid())
      {
        return maskResult;
      }
      for(usize i = 0; i < count; i++)
      {
        if(flagBuffer[i])
        {
          const Vec3<float32> coords = inputGeometry.getCoordsf(chunkStart + i);
          verticesDataStore.setTuple(vertIdx, coords.toArray());
          vertIdx++;
        }
      }
    }
  }
  else
  {
    for(usize idx = 0; idx < totalCells; idx++)
    {
      const Vec3<float32> coords = inputGeometry.getCoordsf(idx);
      verticesDataStore.setTuple(idx, coords.toArray());
    }
  }

  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Copying cell data to vertex geometry"));

  // Resize all preflight-created vertex arrays to the selected tuple count.
  AttributeMatrix& vertexAttrMatrix = vertexGeometry.getVertexAttributeMatrixRef();
  Result<> resizeResult = vertexAttrMatrix.resizeTuples({vertexCount});
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  for(const auto& dataArrayPath : m_InputValues->included_data_array_paths)
  {
    if(m_ShouldCancel)
    {
      return {};
    }

    const auto* srcIDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(dataArrayPath);
    DataPath destDataArrayPath = vertexAttributeMatrixDataPath.createChildPath(srcIDataArrayPtr->getName());
    auto* destDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(destDataArrayPath);
    Result<> copyResult = ExecuteDataFunction(CopyDataFunctor{}, srcIDataArrayPtr->getDataType(), srcIDataArrayPtr, destDataArrayPtr, maskIDataArrayPtr);
    if(copyResult.invalid())
    {
      return copyResult;
    }
  }

  return {};
}
