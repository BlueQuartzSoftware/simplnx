#include "EBSDSegmentFeatures.hpp"

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"

#include <algorithm>
#include <memory>

using namespace nx::core;

namespace
{
/**
 * @brief Finds the buffer slot that holds a slice.
 * @param bufferedSliceZ Z index of the slice in each slot.
 * @param z Z index of the slice to find.
 * @return The slot index, or -1 when no slot holds the slice.
 */
int FindBufferedSlice(const std::array<int64, 2>& bufferedSliceZ, int64 z)
{
  if(bufferedSliceZ[0] == z)
  {
    return 0;
  }
  return bufferedSliceZ[1] == z ? 1 : -1;
}
} // namespace

EBSDSegmentFeatures::EBSDSegmentFeatures(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, EBSDSegmentFeaturesInputValues* inputValues)
: SegmentFeatures(dataStructure, shouldCancel, mesgHandler)
, m_InputValues(inputValues)
{
  m_OrientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  setPeriodic(inputValues->is_periodic);
}

EBSDSegmentFeatures::~EBSDSegmentFeatures() noexcept = default;

Result<> EBSDSegmentFeatures::operator()()
{
  setNeighborScheme(m_InputValues->neighbor_scheme);
  auto* gridGeomPtr = getDataStructure().getDataAs<IGridGeometry>(m_InputValues->image_geometry_path);

  m_QuatsArray = getDataStructure().getDataAs<Float32ArrayType>(m_InputValues->quats_array_path);
  m_CellPhases = getDataStructure().getDataAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
  if(m_InputValues->use_mask)
  {
    try
    {
      m_GoodVoxelsArray = mask_compare_utilities::InstantiateMaskCompare(getDataStructure(), m_InputValues->mask_array_path);
    } catch(const std::out_of_range& exception)
    {
      // This fallback supports callers that bypass parameter preflight.
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_array_path.toString());
      return MakeErrorResult(-485090, message);
    }
  }
  m_CrystalStructures = getDataStructure().getDataAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);

  // Validate positive, unmasked Phases with slice-sized reads before the boolean neighbor callback uses them.
  auto numCrystalStructuresResult = ResolveTupleCount(m_CrystalStructures->getNumberOfTuples(), m_CrystalStructures->getName());
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  const SizeVec3Type dimensions = gridGeomPtr->getDimensions();
  const usize scanBatchSize = std::max<usize>(1, static_cast<usize>(dimensions[0]) * static_cast<usize>(dimensions[1]));
  std::vector<int32> cellPhasesBuffer(scanBatchSize);
  std::vector<uint8> maskBuffer(scanBatchSize, 1);
  IDataArray* maskArrayPtr = m_InputValues->use_mask ? getDataStructure().getDataAs<IDataArray>(m_InputValues->mask_array_path) : nullptr;
  auto& cellPhasesStoreRef = m_CellPhases->getDataStoreRef();
  auto numCellsResult = ResolveTupleCount(cellPhasesStoreRef.getNumberOfTuples(), "cell phases");
  if(numCellsResult.invalid())
  {
    return ConvertResult(std::move(numCellsResult));
  }
  const usize numCells = numCellsResult.value();
  for(usize offset = 0; offset < numCells; offset += scanBatchSize)
  {
    const usize batchSize = std::min(scanBatchSize, numCells - offset);
    if(Result<> phaseReadResult = cellPhasesStoreRef.copyIntoBuffer(offset, nonstd::span<int32>(cellPhasesBuffer.data(), batchSize)); phaseReadResult.invalid())
    {
      return phaseReadResult;
    }
    if(maskArrayPtr != nullptr && maskArrayPtr->getDataType() == DataType::uint8)
    {
      auto& maskStoreRef = maskArrayPtr->getIDataStoreRefAs<AbstractDataStore<uint8>>();
      if(Result<> maskReadResult = maskStoreRef.copyIntoBuffer(offset, nonstd::span<uint8>(maskBuffer.data(), batchSize)); maskReadResult.invalid())
      {
        return maskReadResult;
      }
    }
    else if(maskArrayPtr != nullptr && maskArrayPtr->getDataType() == DataType::boolean)
    {
      auto& maskStoreRef = maskArrayPtr->getIDataStoreRefAs<AbstractDataStore<bool>>();
      auto boolMaskBuffer = std::make_unique<bool[]>(batchSize);
      if(Result<> maskReadResult = maskStoreRef.copyIntoBuffer(offset, nonstd::span<bool>(boolMaskBuffer.get(), batchSize)); maskReadResult.invalid())
      {
        return maskReadResult;
      }
      for(usize batchIdx = 0; batchIdx < batchSize; batchIdx++)
      {
        maskBuffer[batchIdx] = boolMaskBuffer[batchIdx] ? 1 : 0;
      }
    }

    for(usize batchIdx = 0; batchIdx < batchSize; batchIdx++)
    {
      const int32 currentPhaseIdx = cellPhasesBuffer[batchIdx];
      if(currentPhaseIdx <= 0 || (maskArrayPtr != nullptr && maskBuffer[batchIdx] == 0))
      {
        continue;
      }
      if(static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
      {
        return MakeErrorResult(-485092,
                               fmt::format("Cell Phases array '{}' has value {} at voxel index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                                           m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, offset + batchIdx, m_InputValues->crystal_structures_array_path.toString(),
                                           numCrystalStructures, numCrystalStructures));
      }
    }
  }

  m_FeatureIdsArray = getDataStructure().getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);
  m_FeatureIdsArray->fill(0);

  SizeVec3Type udims = gridGeomPtr->getDimensions();
  auto allocateResult = allocateSliceBuffers(static_cast<int64>(udims[0]), static_cast<int64>(udims[1]));
  if(allocateResult.invalid())
  {
    return allocateResult;
  }

  auto& featureIdsStore = m_FeatureIdsArray->getDataStoreRef();
  const bool usesOutOfCoreInput = IsOutOfCore(*m_QuatsArray) || IsOutOfCore(*m_CellPhases) || IsOutOfCore(*m_CrystalStructures) || (maskArrayPtr != nullptr && IsOutOfCore(*maskArrayPtr));
  Result<> segmentResult = executeCCL(gridGeomPtr, featureIdsStore, usesOutOfCoreInput);

  deallocateSliceBuffers();

  if(segmentResult.invalid())
  {
    return segmentResult;
  }
  if(getShouldCancel())
  {
    return {};
  }

  if(getFoundFeatures() < 1)
  {
    return MakeErrorResult(-87000, "No Features were detected: no Cell was eligible to seed a Feature. Every Cell is either excluded by the Mask or has a Phase value of 0 (unindexed).");
  }

  // Feature tuple zero remains reserved for background cells.
  ShapeType tDims = {static_cast<usize>(getFoundFeatures() + 1)};
  auto& cellFeaturesAM = getDataStructure().getDataRefAs<AttributeMatrix>(m_InputValues->cell_feature_attribute_matrix_path);
  if(Result<> resizeResult = cellFeaturesAM.resizeTuples(tDims); resizeResult.invalid())
  {
    return ConvertResult(std::move(resizeResult));
  }

  auto* activeArrayPtr = getDataStructure().getDataAs<UInt8ArrayType>(m_InputValues->active_array_path);
  activeArrayPtr->getDataStore()->fill(1);
  (*activeArrayPtr)[0] = 0;

  // Random IDs improve visual distinction between adjacent features.
  if(m_InputValues->randomize_feature_ids)
  {
    if(Result<> randomizeResult = randomizeFeatureIds(m_FeatureIdsArray, getFoundFeatures() + 1); randomizeResult.invalid())
    {
      return ConvertResult(std::move(randomizeResult));
    }
  }

  return {};
}

bool EBSDSegmentFeatures::isValidVoxel(int64 point) const
{
  if(m_UseSliceBuffers)
  {
    const int64 iz = point / m_BufSliceSize;
    const int slot = FindBufferedSlice(m_BufferedSliceZ, iz);
    if(slot >= 0)
    {
      const usize sliceSize = static_cast<usize>(m_BufSliceSize);
      const usize off = static_cast<usize>(slot) * sliceSize + static_cast<usize>(point - iz * m_BufSliceSize);
      if(m_InputValues->use_mask && m_MaskBuffer[off] == 0)
      {
        return false;
      }
      if(m_PhaseBuffer[off] <= 0)
      {
        return false;
      }
      return true;
    }
    return false;
  }

  if(m_InputValues->use_mask && !m_GoodVoxelsArray->isTrue(point))
  {
    return false;
  }
  AbstractDataStore<int32>& cellPhases = m_CellPhases->getDataStoreRef();
  return cellPhases[point] > 0;
}

bool EBSDSegmentFeatures::areNeighborsSimilar(int64 point1, int64 point2) const
{
  if(m_UseSliceBuffers)
  {
    const int64 iz1 = point1 / m_BufSliceSize;
    const int slot1 = FindBufferedSlice(m_BufferedSliceZ, iz1);
    const int64 iz2 = point2 / m_BufSliceSize;
    const int slot2 = FindBufferedSlice(m_BufferedSliceZ, iz2);

    if(slot1 >= 0 && slot2 >= 0)
    {
      const usize sliceSize = static_cast<usize>(m_BufSliceSize);
      const usize off1 = static_cast<usize>(slot1) * sliceSize + static_cast<usize>(point1 - iz1 * m_BufSliceSize);
      const usize off2 = static_cast<usize>(slot2) * sliceSize + static_cast<usize>(point2 - iz2 * m_BufSliceSize);

      if(m_InputValues->use_mask && m_MaskBuffer[off2] == 0)
      {
        return false;
      }
      const int32 currentPhaseIdx = m_PhaseBuffer[off1];
      const int32 neighborCellPhaseIdx = m_PhaseBuffer[off2];
      if(neighborCellPhaseIdx <= 0)
      {
        return false;
      }
      if(currentPhaseIdx != neighborCellPhaseIdx)
      {
        return false;
      }

      const uint32 currentLaueIndex = m_CrystalStructuresCache[static_cast<usize>(currentPhaseIdx)];
      if(currentLaueIndex >= m_OrientationOps.size())
      {
        return false;
      }

      const usize q1Base = static_cast<usize>(slot1) * sliceSize * 4 + static_cast<usize>(point1 - iz1 * m_BufSliceSize) * 4;
      const usize q2Base = static_cast<usize>(slot2) * sliceSize * 4 + static_cast<usize>(point2 - iz2 * m_BufSliceSize) * 4;

      // Identical quaternions have exactly zero misorientation. This is the
      // overwhelmingly common case inside grains and avoids the substantially
      // more expensive symmetry-operator calculation without changing the
      // tolerance semantics.
      if(m_QuatBuffer[q1Base] == m_QuatBuffer[q2Base] && m_QuatBuffer[q1Base + 1] == m_QuatBuffer[q2Base + 1] && m_QuatBuffer[q1Base + 2] == m_QuatBuffer[q2Base + 2] &&
         m_QuatBuffer[q1Base + 3] == m_QuatBuffer[q2Base + 3])
      {
        return 0.0F < m_InputValues->misorientation_tolerance;
      }

      const ebsdlib::QuatD q1(m_QuatBuffer[q1Base], m_QuatBuffer[q1Base + 1], m_QuatBuffer[q1Base + 2], m_QuatBuffer[q1Base + 3]);
      const ebsdlib::QuatD q2(m_QuatBuffer[q2Base], m_QuatBuffer[q2Base + 1], m_QuatBuffer[q2Base + 2], m_QuatBuffer[q2Base + 3]);

      ebsdlib::AxisAngleDType axisAngle = m_OrientationOps[currentLaueIndex]->calculateMisorientation(q1, q2);
      float32 w = static_cast<float32>(axisAngle[3]);

      return w < m_InputValues->misorientation_tolerance;
    }
    return false;
  }

  if(!isValidVoxel(point2))
  {
    return false;
  }

  const AbstractDataStore<int32>& cellPhasesStoreRef = m_CellPhases->getDataStoreRef();

  const int32 currentPhaseIdx = cellPhasesStoreRef[point1];
  const int32 neighborCellPhaseIdx = cellPhasesStoreRef[point2];
  if(currentPhaseIdx != neighborCellPhaseIdx)
  {
    return false;
  }

  const uint32 currentLaueIndex = (*m_CrystalStructures)[currentPhaseIdx];
  if(currentLaueIndex >= m_OrientationOps.size())
  {
    return false;
  }

  Float32ArrayType& quats = *m_QuatsArray;
  if(quats[point1 * 4] == quats[point2 * 4] && quats[point1 * 4 + 1] == quats[point2 * 4 + 1] && quats[point1 * 4 + 2] == quats[point2 * 4 + 2] && quats[point1 * 4 + 3] == quats[point2 * 4 + 3])
  {
    return 0.0F < m_InputValues->misorientation_tolerance;
  }

  const ebsdlib::QuatD q1(quats[point1 * 4], quats[point1 * 4 + 1], quats[point1 * 4 + 2], quats[point1 * 4 + 3]);
  const ebsdlib::QuatD q2(quats[point2 * 4], quats[point2 * 4 + 1], quats[point2 * 4 + 2], quats[point2 * 4 + 3]);

  ebsdlib::AxisAngleDType axisAngle = m_OrientationOps[currentLaueIndex]->calculateMisorientation(q1, q2);
  float32 w = static_cast<float32>(axisAngle[3]);

  return w < m_InputValues->misorientation_tolerance;
}

Result<> EBSDSegmentFeatures::allocateSliceBuffers(int64 dimX, int64 dimY)
{
  m_BufSliceSize = dimX * dimY;
  const usize sliceSize = static_cast<usize>(m_BufSliceSize);
  m_QuatBuffer.resize(2 * sliceSize * 4);
  m_PhaseBuffer.resize(2 * sliceSize);
  m_MaskBuffer.resize(2 * sliceSize);
  m_BufferedSliceZ[0] = -1;
  m_BufferedSliceZ[1] = -1;
  m_BufferUseSequence = {0, 0};
  m_NextBufferUseSequence = 1;
  m_UseSliceBuffers = true;

  // The local crystal cache avoids inner-loop OOC access.
  auto numCrystalStructuresResult = ResolveTupleCount(m_CrystalStructures->getNumberOfTuples(), m_CrystalStructures->getName());
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  m_CrystalStructuresCache.resize(numCrystalStructures);
  auto readResult = m_CrystalStructures->getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(m_CrystalStructuresCache.data(), numCrystalStructures));
  if(readResult.invalid())
  {
    return readResult;
  }
  return {};
}

void EBSDSegmentFeatures::deallocateSliceBuffers()
{
  m_UseSliceBuffers = false;
  m_QuatBuffer = std::vector<float32>();
  m_PhaseBuffer = std::vector<int32>();
  m_MaskBuffer = std::vector<uint8>();
  m_CrystalStructuresCache = std::vector<uint32>();
  m_BufferedSliceZ[0] = -1;
  m_BufferedSliceZ[1] = -1;
  m_BufferUseSequence = {0, 0};
  m_NextBufferUseSequence = 1;
}

Result<> EBSDSegmentFeatures::prepareForSlice(int64 iz, int64 /*dimX*/, int64 /*dimY*/, int64 /*dimZ*/)
{
  if(iz < 0)
  {
    m_UseSliceBuffers = false;
    return {};
  }

  if(!m_UseSliceBuffers)
  {
    return {};
  }

  int slot = FindBufferedSlice(m_BufferedSliceZ, iz);
  if(slot >= 0)
  {
    m_BufferUseSequence[static_cast<usize>(slot)] = m_NextBufferUseSequence++;
    return {};
  }
  if(m_BufferedSliceZ[0] < 0)
  {
    slot = 0;
  }
  else if(m_BufferedSliceZ[1] < 0)
  {
    slot = 1;
  }
  else
  {
    slot = m_BufferUseSequence[0] <= m_BufferUseSequence[1] ? 0 : 1;
  }

  const usize sliceSize = static_cast<usize>(m_BufSliceSize);
  const usize slotOffset = static_cast<usize>(slot) * sliceSize;
  const usize quatSlotOffset = slotOffset * 4;
  const int64 baseIndex = iz * m_BufSliceSize;

  AbstractDataStore<float32>& quatStore = m_QuatsArray->getDataStoreRef();
  auto quatReadResult = quatStore.copyIntoBuffer(static_cast<usize>(baseIndex) * 4, nonstd::span<float32>(m_QuatBuffer.data() + quatSlotOffset, sliceSize * 4));
  if(quatReadResult.invalid())
  {
    return quatReadResult;
  }

  AbstractDataStore<int32>& cellPhasesStoreRef = m_CellPhases->getDataStoreRef();
  auto phaseReadResult = cellPhasesStoreRef.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<int32>(m_PhaseBuffer.data() + slotOffset, sliceSize));
  if(phaseReadResult.invalid())
  {
    return phaseReadResult;
  }

  if(m_InputValues->use_mask && m_GoodVoxelsArray != nullptr)
  {
    auto& maskArray = getDataStructure().getDataRefAs<IDataArray>(m_InputValues->mask_array_path);
    if(maskArray.getDataType() == DataType::uint8)
    {
      auto& typedStore = maskArray.getIDataStoreRefAs<AbstractDataStore<uint8>>();
      auto maskReadResult = typedStore.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<uint8>(m_MaskBuffer.data() + slotOffset, sliceSize));
      if(maskReadResult.invalid())
      {
        return maskReadResult;
      }
    }
    else if(maskArray.getDataType() == DataType::boolean)
    {
      auto& typedStore = maskArray.getIDataStoreRefAs<AbstractDataStore<bool>>();
      auto boolBuf = std::make_unique<bool[]>(sliceSize);
      auto maskReadResult = typedStore.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<bool>(boolBuf.get(), sliceSize));
      if(maskReadResult.invalid())
      {
        return maskReadResult;
      }
      for(usize i = 0; i < sliceSize; i++)
      {
        m_MaskBuffer[slotOffset + i] = boolBuf[i] ? 1 : 0;
      }
    }
    else
    {
      return MakeErrorResult(-485091, "EBSDSegmentFeatures mask storage must be Bool or UInt8.");
    }
  }
  else
  {
    std::fill(m_MaskBuffer.begin() + static_cast<std::ptrdiff_t>(slotOffset), m_MaskBuffer.begin() + static_cast<std::ptrdiff_t>(slotOffset) + static_cast<std::ptrdiff_t>(sliceSize),
              static_cast<uint8>(1));
  }

  m_BufferedSliceZ[slot] = iz;
  m_BufferUseSequence[static_cast<usize>(slot)] = m_NextBufferUseSequence++;
  return {};
}
