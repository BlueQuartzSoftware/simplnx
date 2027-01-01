#include "ComputeMisorientations.hpp"

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/DataArray.hpp"

#include <EbsdLib/LaueOps/LaueOps.h>
#include <EbsdLib/Orientation/OrientationFwd.hpp>

#include <nonstd/span.hpp>

#include <algorithm>
#include <concepts>
#include <memory>
#include <vector>

using namespace nx::core;

namespace
{
/// Maximum tuple count per transfer bounds local memory.
constexpr usize k_MaxChunkTuples = 65536;
constexpr usize k_EulerComponents = 3;
constexpr usize k_OutputComponents = 4;

usize CalculateChunkTuples(const AbstractDataStore<float32>& inputOrientationsRef)
{
  const usize totalTuples = RequireTupleCount(inputOrientationsRef.getNumberOfTuples());
  const ShapeType& tupleShape = inputOrientationsRef.getTupleShape().requireDimensions();
  if(totalTuples == 0 || tupleShape.size() <= 1 || tupleShape.front() == 0)
  {
    return std::max<usize>(1, std::min(k_MaxChunkTuples, totalTuples));
  }

  // Whole slabs use the OOC rectangular-hyperslab path without unbounded scratch.
  const usize slabTuples = totalTuples / tupleShape.front();
  if(slabTuples == 0 || slabTuples > k_MaxChunkTuples)
  {
    return k_MaxChunkTuples;
  }
  const usize slabsPerChunk = std::max<usize>(1, k_MaxChunkTuples / slabTuples);
  return std::min(totalTuples, slabTuples * slabsPerChunk);
}

void ComputeMisorientation(const ebsdlib::QuatD& q1, const ebsdlib::QuatD& q2, float32* outputMisorientations, usize currentLaueIndex, const std::vector<ebsdlib::LaueOps::Pointer>& orientationOps,
                           usize tupleIdx)
{
  const ebsdlib::AxisAngleDType axisAngle = orientationOps[currentLaueIndex]->calculateMisorientation(q1, q2);

  const usize outputOffset = tupleIdx * k_OutputComponents;
  outputMisorientations[outputOffset] = static_cast<float32>(axisAngle[0]);
  outputMisorientations[outputOffset + 1] = static_cast<float32>(axisAngle[1]);
  outputMisorientations[outputOffset + 2] = static_cast<float32>(axisAngle[2]);
  outputMisorientations[outputOffset + 3] = static_cast<float32>(axisAngle[3] * nx::core::constants::k_180OverPiD);
}

/**
 * @class ISecondOrientationProvider
 * @brief Base of the providers of the second orientation. ComputeMisorientationChunks() calls prepareChunk() once per
 * chunk before it computes the chunk's misorientations.
 *
 * Only prepareChunk() is virtual. ComputeMisorientationChunks() is a template on the concrete provider, so the
 * per-tuple computeMisorientation() stays a direct, non-virtual call.
 */
class ISecondOrientationProvider
{
public:
  virtual ~ISecondOrientationProvider() noexcept = default;

  /**
   * @brief Prepares the second orientations of one chunk.
   * @param tupleOffset First tuple of the chunk.
   * @param tupleCount Number of tuples in the chunk.
   * @return Success, or a bulk-I/O error.
   */
  virtual Result<> prepareChunk(usize tupleOffset, usize tupleCount) = 0;

protected:
  ISecondOrientationProvider() = default;
  ISecondOrientationProvider(const ISecondOrientationProvider&) = default;
  ISecondOrientationProvider(ISecondOrientationProvider&&) noexcept = default;
  ISecondOrientationProvider& operator=(const ISecondOrientationProvider&) = default;
  ISecondOrientationProvider& operator=(ISecondOrientationProvider&&) noexcept = default;
};

/**
 * @class ArraysSecondOrientationProvider
 * @brief Provides a second orientation from local Euler buffers.
 */
class ArraysSecondOrientationProvider final : public ISecondOrientationProvider
{
public:
  ArraysSecondOrientationProvider(const AbstractDataStore<float32>& inputOrientationsRef, usize chunkTuples)
  : m_InputOrientationsRef(inputOrientationsRef)
  , m_EulersBuffer(std::make_unique<float32[]>(chunkTuples * k_EulerComponents))
  {
  }

  Result<> prepareChunk(usize tupleOffset, usize tupleCount) override
  {
    return m_InputOrientationsRef.copyIntoBuffer(tupleOffset * k_EulerComponents, nonstd::span<float32>(m_EulersBuffer.get(), tupleCount * k_EulerComponents));
  }

  void computeMisorientation(const ebsdlib::QuatD& q1, usize currentLaueIndex, const std::vector<ebsdlib::LaueOps::Pointer>& orientationOps, float32* outputMisorientations, usize tupleIdx) const
  {
    const usize eulerOffset = tupleIdx * k_EulerComponents;
    const ebsdlib::QuatD q2 = ebsdlib::EulerDType(m_EulersBuffer[eulerOffset], m_EulersBuffer[eulerOffset + 1], m_EulersBuffer[eulerOffset + 2]).toQuaternion();
    ComputeMisorientation(q1, q2, outputMisorientations, currentLaueIndex, orientationOps, tupleIdx);
  }

private:
  const AbstractDataStore<float32>& m_InputOrientationsRef;
  std::unique_ptr<float32[]> m_EulersBuffer;
};

/**
 * @class ReferenceSecondOrientationProvider
 * @brief Provides one fixed second orientation.
 */
class ReferenceSecondOrientationProvider final : public ISecondOrientationProvider
{
public:
  explicit ReferenceSecondOrientationProvider(const ebsdlib::QuatD& referenceOrientation)
  : m_ReferenceOrientation(referenceOrientation)
  {
  }

  Result<> prepareChunk(usize /*tupleOffset*/, usize /*tupleCount*/) override
  {
    return {};
  }

  void computeMisorientation(const ebsdlib::QuatD& q1, usize currentLaueIndex, const std::vector<ebsdlib::LaueOps::Pointer>& orientationOps, float32* outputMisorientations, usize tupleIdx) const
  {
    ComputeMisorientation(q1, m_ReferenceOrientation, outputMisorientations, currentLaueIndex, orientationOps, tupleIdx);
  }

private:
  ebsdlib::QuatD m_ReferenceOrientation;
};

/**
 * @brief Computes misorientations through bounded chunks.
 * @tparam SecondOrientationProvider Provides the second orientation; derives from ISecondOrientationProvider.
 * @param dataStructure Provides selected arrays.
 * @param inputValues Identifies selected arrays and mode.
 * @param secondOrientationProvider Provides second orientations.
 * @param chunkTuples Specifies tuples per transfer.
 * @param shouldCancel Signals cancellation.
 * @return Success, or a bulk-I/O error.
 */
template <typename SecondOrientationProvider>
requires std::derived_from<SecondOrientationProvider, ISecondOrientationProvider>
Result<> ComputeMisorientationChunks(DataStructure& dataStructure, const ComputeMisorientationsInputValues& inputValues, SecondOrientationProvider& secondOrientationProvider, usize chunkTuples,
                                     const std::atomic_bool& shouldCancel)
{
  const auto& inputOrientationsStoreRef = dataStructure.getDataRefAs<Float32ArrayType>(inputValues.input_orientation_path1).getDataStoreRef();
  const auto& cellPhasesStoreRef = dataStructure.getDataRefAs<Int32ArrayType>(inputValues.input_phases_array_path).getDataStoreRef();
  const auto& crystalStructuresStoreRef = dataStructure.getDataRefAs<UInt32ArrayType>(inputValues.input_crystal_structures_array_path).getDataStoreRef();
  auto& outputMisorientationsStoreRef = dataStructure.getDataRefAs<Float32ArrayType>(inputValues.output_misorientations_path).getDataStoreRef();

  if(shouldCancel)
  {
    return {};
  }

  auto numCrystalStructuresResult = ResolveTupleCount(crystalStructuresStoreRef.getNumberOfTuples(), "crystal structures");
  if(numCrystalStructuresResult.invalid())
  {
    return ConvertResult(std::move(numCrystalStructuresResult));
  }
  const usize numCrystalStructures = numCrystalStructuresResult.value();
  std::vector<uint32> crystalStructuresCache(numCrystalStructures);
  Result<> result = crystalStructuresStoreRef.copyIntoBuffer(0, nonstd::span<uint32>(crystalStructuresCache.data(), crystalStructuresCache.size()));
  if(result.invalid())
  {
    return result;
  }

  const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
  auto totalTuplesResult = ResolveTupleCount(inputOrientationsStoreRef.getNumberOfTuples(), "input orientations");
  if(totalTuplesResult.invalid())
  {
    return ConvertResult(std::move(totalTuplesResult));
  }
  const usize totalTuples = totalTuplesResult.value();
  if(totalTuples == 0)
  {
    return {};
  }
  auto inputOrientationsBuffer = std::make_unique<float32[]>(chunkTuples * k_EulerComponents);
  auto cellPhasesBuffer = std::make_unique<int32[]>(chunkTuples);
  auto outputMisorientationsBuffer = std::make_unique<float32[]>(chunkTuples * k_OutputComponents);

  for(usize tupleOffset = 0; tupleOffset < totalTuples; tupleOffset += chunkTuples)
  {
    if(shouldCancel)
    {
      return {};
    }

    const usize tupleCount = std::min(chunkTuples, totalTuples - tupleOffset);
    result = inputOrientationsStoreRef.copyIntoBuffer(tupleOffset * k_EulerComponents, nonstd::span<float32>(inputOrientationsBuffer.get(), tupleCount * k_EulerComponents));
    if(result.invalid())
    {
      return result;
    }
    result = cellPhasesStoreRef.copyIntoBuffer(tupleOffset, nonstd::span<int32>(cellPhasesBuffer.get(), tupleCount));
    if(result.invalid())
    {
      return result;
    }
    result = secondOrientationProvider.prepareChunk(tupleOffset, tupleCount);
    if(result.invalid())
    {
      return result;
    }

    for(usize tupleIdx = 0; tupleIdx < tupleCount; tupleIdx++)
    {
      const usize outputOffset = tupleIdx * k_OutputComponents;
      const int32 currentPhaseIdx = cellPhasesBuffer[tupleIdx];
      if(currentPhaseIdx > 0)
      {
        if(static_cast<usize>(currentPhaseIdx) >= numCrystalStructures)
        {
          return MakeErrorResult(
              -68064, fmt::format("Cell Phases array '{}' has value {} at tuple index {}, but Crystal Structures array '{}' contains {} tuples. Valid positive Phase indices are in [1, {}).",
                                  inputValues.input_phases_array_path.toString(), currentPhaseIdx, tupleOffset + tupleIdx, inputValues.input_crystal_structures_array_path.toString(),
                                  numCrystalStructures, numCrystalStructures));
        }
        const usize eulerOffset = tupleIdx * k_EulerComponents;
        const ebsdlib::QuatD q1 = ebsdlib::EulerDType(inputOrientationsBuffer[eulerOffset], inputOrientationsBuffer[eulerOffset + 1], inputOrientationsBuffer[eulerOffset + 2]).toQuaternion();
        const usize currentLaueIndex = static_cast<usize>(crystalStructuresCache[static_cast<usize>(currentPhaseIdx)]);
        if(currentLaueIndex >= orientationOps.size())
        {
          return MakeErrorResult(-68065, fmt::format("Crystal Structures array '{}' has value {} at Phase index {}, but only {} Laue operations are available. Valid Laue indices are in [0, {}).",
                                                     inputValues.input_crystal_structures_array_path.toString(), currentLaueIndex, currentPhaseIdx, orientationOps.size(), orientationOps.size()));
        }
        secondOrientationProvider.computeMisorientation(q1, currentLaueIndex, orientationOps, outputMisorientationsBuffer.get(), tupleIdx);
      }
      else
      {
        outputMisorientationsBuffer[outputOffset] = 0.0F;
        outputMisorientationsBuffer[outputOffset + 1] = 0.0F;
        outputMisorientationsBuffer[outputOffset + 2] = 0.0F;
        outputMisorientationsBuffer[outputOffset + 3] = 0.0F;
      }
    }

    result = outputMisorientationsStoreRef.copyFromBuffer(tupleOffset * k_OutputComponents, nonstd::span<const float32>(outputMisorientationsBuffer.get(), tupleCount * k_OutputComponents));
    if(result.invalid())
    {
      return result;
    }
  }

  return {};
}
} // namespace

ComputeMisorientations::ComputeMisorientations(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                                               ComputeMisorientationsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(messageHandler)
{
}

Result<> ComputeMisorientations::ValidateReferenceAxis(const ComputeMisorientationsInputValues& inputValues)
{
  if(inputValues.computation_type != compute_misorientations_constants::k_UseReferenceAxesIndex)
  {
    return {};
  }
  const auto& reference = inputValues.reference_orientation;
  if(!orientation_utilities::NormalizeDirection(reference[0], reference[1], reference[2]).has_value())
  {
    return MakeErrorResult(k_InvalidReferenceAxisError,
                           fmt::format("The axis of the Reference Axis-Angle is [{}, {}, {}]. The axis needs finite components and a length greater than 0. Enter an axis such as [0, 0, 1].",
                                       reference[0], reference[1], reference[2]));
  }
  return {};
}

Result<> ComputeMisorientations::operator()()
{
  if(m_InputValues->computation_type == compute_misorientations_constants::k_UseArraysIndex)
  {
    const auto& inputOrientations1Ref = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_orientation_path1).getDataStoreRef();
    const auto& inputOrientations2Ref = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_orientation_path2).getDataStoreRef();
    const usize chunkTuples = CalculateChunkTuples(inputOrientations1Ref);
    ArraysSecondOrientationProvider secondOrientationProvider(inputOrientations2Ref, chunkTuples);
    return ComputeMisorientationChunks(m_DataStructure, *m_InputValues, secondOrientationProvider, chunkTuples, m_ShouldCancel);
  }

  if(m_InputValues->computation_type == compute_misorientations_constants::k_UseReferenceAxesIndex)
  {
    const auto& inputOrientations1Ref = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_orientation_path1).getDataStoreRef();
    const usize chunkTuples = CalculateChunkTuples(inputOrientations1Ref);
    const std::optional<std::array<float64, 3>> normalizedAxis =
        orientation_utilities::NormalizeDirection(m_InputValues->reference_orientation[0], m_InputValues->reference_orientation[1], m_InputValues->reference_orientation[2]);
    if(!normalizedAxis.has_value())
    {
      // Preflight already rejects this axis. Return the same error in case execute runs without it.
      return ValidateReferenceAxis(*m_InputValues);
    }
    const std::array<float64, 3>& axis = *normalizedAxis;
    const ebsdlib::AxisAngleDType referenceOrientation(axis[0], axis[1], axis[2], m_InputValues->reference_orientation[3] * nx::core::constants::k_PiOver180D);
    const ebsdlib::QuatD referenceQuaternion = referenceOrientation.toQuaternion();
    ReferenceSecondOrientationProvider secondOrientationProvider(referenceQuaternion);
    return ComputeMisorientationChunks(m_DataStructure, *m_InputValues, secondOrientationProvider, chunkTuples, m_ShouldCancel);
  }

  return {};
}
