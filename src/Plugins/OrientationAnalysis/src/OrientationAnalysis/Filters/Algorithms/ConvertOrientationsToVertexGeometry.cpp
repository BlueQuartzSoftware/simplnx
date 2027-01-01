#include "ConvertOrientationsToVertexGeometry.hpp"

#include "simplnx/DataStructure/Geometry/VertexGeom.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/AxisAngle.hpp>
#include <EbsdLib/Orientation/OrientationFwd.hpp>
#include <EbsdLib/Orientation/Quaternion.hpp>

#include <nonstd/span.hpp>

#include <algorithm>
#include <memory>

using namespace nx::core;

namespace
{
// Fixed chunks bound local conversion memory.
constexpr usize k_ChunkSize = 4096;

/**
 * @struct CopyDataFunctor
 * @brief Copies one selected array to the vertex attribute matrix.
 */
struct CopyDataFunctor
{
  template <typename T>
  void operator()(const IDataArray* srcIArray, IDataArray* destIArray)
  {
    const auto& srcArray = srcIArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    auto& destArray = destIArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    destArray.copyFrom(0, srcArray, 0, RequireTupleCount(srcArray.getNumberOfTuples()));
  }
};

// Converts a float32 orientation chunk to quaternions.
template <class InputFType>
void ConvertChunkToQuaternion(const float32* inBuffer, usize chunkTuples, usize inNumComps, float32* outQuatBuffer)
{
  for(usize t = 0; t < chunkTuples; ++t)
  {
    InputFType inputInstance;
    const usize inOff = t * inNumComps;
    for(usize c = 0; c < inNumComps; ++c)
    {
      inputInstance[c] = inBuffer[inOff + c];
    }
    const ebsdlib::QuaternionFType quat = inputInstance.toQuaternion();
    const usize outOff = t * 4;
    for(usize c = 0; c < 4; ++c)
    {
      outQuatBuffer[outOff + c] = quat[c];
    }
  }
}

// Selects the EbsdLib representation for one bounded conversion chunk.
void ConvertChunkToQuaternionByType(ebsdlib::orientations::Type inputType, const float32* inBuffer, usize chunkTuples, usize inNumComps, float32* outQuatBuffer)
{
  switch(inputType)
  {
  case ebsdlib::orientations::Type::Euler:
    ConvertChunkToQuaternion<ebsdlib::EulerFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::OrientationMatrix:
    ConvertChunkToQuaternion<ebsdlib::OrientationMatrixFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Quaternion:
    ConvertChunkToQuaternion<ebsdlib::QuaternionFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::AxisAngle:
    ConvertChunkToQuaternion<ebsdlib::AxisAngleFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Rodrigues:
    ConvertChunkToQuaternion<ebsdlib::RodriguesFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Homochoric:
    ConvertChunkToQuaternion<ebsdlib::HomochoricFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Cubochoric:
    ConvertChunkToQuaternion<ebsdlib::CubochoricFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Stereographic:
    ConvertChunkToQuaternion<ebsdlib::StereographicFType>(inBuffer, chunkTuples, inNumComps, outQuatBuffer);
    break;
  case ebsdlib::orientations::Type::Unknown:
    break;
  }
}
} // namespace

ConvertOrientationsToVertexGeometry::ConvertOrientationsToVertexGeometry(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                                                         ConvertOrientationsToVertexGeometryInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ConvertOrientationsToVertexGeometry::operator()()
{
  if(m_ShouldCancel)
  {
    return {};
  }

  const auto& orientations = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->input_orientation_array_path);
  std::vector<DataObject::IdType> required = {orientations.getId()};
  if(m_InputValues->convert_to_fundamental_zone)
  {
    required.push_back(m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path).getId());
    required.push_back(m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path).getId());
  }
  for(const auto& path : m_InputValues->data_path_copy_sources)
  {
    required.push_back(m_DataStructure.getDataRefAs<IDataArray>(path).getId());
  }
  auto resolved = m_DataStructure.validateResolvedTupleShapes(required);
  if(resolved.invalid())
  {
    return resolved;
  }

  auto* inputArrayF32Ptr = m_DataStructure.getDataAs<Float32ArrayType>(m_InputValues->input_orientation_array_path);
  auto* inputArrayF64Ptr = (inputArrayF32Ptr != nullptr) ? nullptr : m_DataStructure.getDataAs<Float64ArrayType>(m_InputValues->input_orientation_array_path);

  const usize numTuples = RequireTupleCount(orientations.getNumberOfTuples());
  const usize inNumComps = orientations.getNumberOfComponents();

  auto* cellPhasesArrayPtr = m_DataStructure.getDataAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
  auto* crystalStructuresArrayPtr = m_DataStructure.getDataAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  auto& outputVertexGeom = m_DataStructure.getDataRefAs<VertexGeom>(m_InputValues->output_vertex_geometry_path);
  Float32ArrayType& vertices = outputVertexGeom.getVerticesRef();
  auto& verticesStoreRef = vertices.getDataStoreRef();

  // The local ensemble cache avoids per-tuple phase access.
  std::vector<uint32> crystalStructuresCache;
  if(m_InputValues->convert_to_fundamental_zone)
  {
    auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresArrayPtr->getNumberOfTuples(), crystalStructuresArrayPtr->getName());
    if(numCrystalStructuresResult.invalid())
    {
      return ConvertResult(std::move(numCrystalStructuresResult));
    }
    const usize numCrystalStructures = numCrystalStructuresResult.value();
    crystalStructuresCache.resize(numCrystalStructures);
    if(Result<> ioResult = crystalStructuresArrayPtr->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), numCrystalStructures)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }
  }
  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();

  // Bounded chunk buffers, reused every iteration -- none of these scale with numTuples.
  auto inBuffer = std::make_unique<float32[]>(k_ChunkSize * inNumComps);
  auto quatBuffer = std::make_unique<float32[]>(k_ChunkSize * 4);
  auto outVertBuffer = std::make_unique<float32[]>(k_ChunkSize * 3);
  std::unique_ptr<float64[]> f64Buffer;
  if(inputArrayF64Ptr != nullptr)
  {
    f64Buffer = std::make_unique<float64[]>(k_ChunkSize * inNumComps);
  }
  std::unique_ptr<int32[]> phasesBuffer;
  if(m_InputValues->convert_to_fundamental_zone)
  {
    phasesBuffer = std::make_unique<int32[]>(k_ChunkSize);
  }

  usize tupleIdx = 0;
  while(tupleIdx < numTuples)
  {
    // Poll for cancellation once per chunk (not per tuple) so a large out-of-core conversion
    // can be interrupted without paying a per-tuple branch cost.
    if(m_ShouldCancel)
    {
      return {};
    }

    const usize chunkTuples = std::min(k_ChunkSize, numTuples - tupleIdx);
    const usize inElemCount = chunkTuples * inNumComps;

    if(inputArrayF32Ptr != nullptr)
    {
      if(Result<> ioResult = inputArrayF32Ptr->getDataStoreRef().copyIntoBuffer(tupleIdx * inNumComps, nonstd::span<float32>(inBuffer.get(), inElemCount)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
    }
    else
    {
      if(Result<> ioResult = inputArrayF64Ptr->getDataStoreRef().copyIntoBuffer(tupleIdx * inNumComps, nonstd::span<float64>(f64Buffer.get(), inElemCount)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
      std::transform(f64Buffer.get(), f64Buffer.get() + inElemCount, inBuffer.get(), [](float64 value) { return static_cast<float32>(value); });
    }

    ConvertChunkToQuaternionByType(m_InputValues->input_orientation_type, inBuffer.get(), chunkTuples, inNumComps, quatBuffer.get());

    if(m_InputValues->convert_to_fundamental_zone)
    {
      if(Result<> ioResult = cellPhasesArrayPtr->getDataStoreRef().copyIntoBuffer(tupleIdx, nonstd::span<int32>(phasesBuffer.get(), chunkTuples)); ioResult.invalid())
      {
        return ConvertResult(std::move(ioResult));
      }
    }

    for(usize chunkTupleIdx = 0; chunkTupleIdx < chunkTuples; ++chunkTupleIdx)
    {
      const usize quatOff = chunkTupleIdx * 4;
      ebsdlib::QuatD quat(quatBuffer[quatOff + 0], quatBuffer[quatOff + 1], quatBuffer[quatOff + 2], quatBuffer[quatOff + 3]);
      if(m_InputValues->convert_to_fundamental_zone)
      {
        const int32 currentPhaseIdx = phasesBuffer[chunkTupleIdx];
        if(currentPhaseIdx < 0 || static_cast<usize>(currentPhaseIdx) >= crystalStructuresCache.size())
        {
          return MakeErrorResult(-1005, fmt::format("Cell Phases array '{}' has value {} at tuple index {}, but Crystal Structures array '{}' contains {} tuples. Valid Phase indices are in [0, {}).",
                                                    m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, tupleIdx + chunkTupleIdx,
                                                    m_InputValues->crystal_structures_array_path.toString(), crystalStructuresCache.size(), crystalStructuresCache.size()));
        }
        const uint32 currentLaueIndex = crystalStructuresCache[currentPhaseIdx];
        quat = (currentLaueIndex < orientationOps.size()) ? orientationOps[currentLaueIndex]->getFZQuat(quat) : ebsdlib::QuatD(0, 0, 0, 1);
      }

      const ebsdlib::StereographicDType st = ebsdlib::QuaternionDType(quat.getPositiveOrientation()).toStereographic();
      const usize outOff = chunkTupleIdx * 3;
      outVertBuffer[outOff + 0] = static_cast<float32>(st[0]);
      outVertBuffer[outOff + 1] = static_cast<float32>(st[1]);
      outVertBuffer[outOff + 2] = static_cast<float32>(st[2]);
    }

    if(Result<> ioResult = verticesStoreRef.copyFromBuffer(tupleIdx * 3, nonstd::span<const float32>(outVertBuffer.get(), chunkTuples * 3)); ioResult.invalid())
    {
      return ConvertResult(std::move(ioResult));
    }

    tupleIdx += chunkTuples;
  }

  // Copy over the DataArrays to the new Vertex Geometry. This already uses a bulk copyFrom()
  // (see CopyDataFunctor above), so it is not part of the chunked streaming above.
  DataPath vertexAttrMatrixPath = m_InputValues->output_vertex_geometry_path.createChildPath(m_InputValues->output_vertex_attr_matrix_name);
  for(const auto& sourceDataPath : m_InputValues->data_path_copy_sources)
  {
    auto* sourceDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(sourceDataPath);
    DataPath destinationDataPath = vertexAttrMatrixPath.createChildPath(sourceDataArrayPtr->getName());
    auto* destinationDataArrayPtr = m_DataStructure.getDataAs<IDataArray>(destinationDataPath);
    ExecuteDataFunction(CopyDataFunctor{}, sourceDataArrayPtr->getDataType(), sourceDataArrayPtr, destinationDataArrayPtr);
  }

  return {};
}
