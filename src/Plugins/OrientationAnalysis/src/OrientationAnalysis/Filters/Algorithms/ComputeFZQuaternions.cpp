#include "ComputeFZQuaternions.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include "EbsdLib/Core/EbsdLibConstants.h"
#include "EbsdLib/LaueOps/LaueOps.h"

#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

using namespace nx::core;

namespace
{
constexpr usize k_QuaternionComponents = 4;
constexpr usize k_ProgressChunkTuples = 4096;

/**
 * @brief Number of tuples held by the OOC streaming path at one time.
 *
 * This chunk bounds local memory and amortizes OOC transfer overhead.
 */
constexpr usize k_ChunkTuples = 65536;

/**
 * @brief Creates an out-of-range phase error.
 * @param numPhases Specifies crystal-structure array tuples.
 * @param warningCount Specifies invalid phase IDs.
 * @return Success when warningCount is zero, or error -49008 otherwise.
 */
Result<> CreatePhaseErrorResult(int32 numPhases, int32 warningCount)
{
  if(warningCount <= 0)
  {
    return {};
  }

  std::string errorMessage = fmt::format("The Ensemble Phase information only references {} phase(s) but {} cell(s) had a phase value greater than {}. \
This indicates a problem with the input cell phase data. DREAM3D-NX may have given INCORRECT RESULTS.",
                                         numPhases - 1, warningCount, numPhases - 1);

  return MakeErrorResult<>(-49008, errorMessage);
}

/**
 * @class GenerateFZQuatsAbstractImpl
 * @brief Parallel fallback worker for forced-direct execution on non-contiguous stores.
 * @tparam MaskArrayType Specifies the mask array type.
 *
 * Normal in-memory execution uses GenerateFZQuatsContiguousImpl. This worker
 * supports tests that force Direct for another store type.
 */
template <typename MaskArrayType>
class GenerateFZQuatsAbstractImpl
{
public:
  GenerateFZQuatsAbstractImpl(Float32ArrayType& quats, Int32ArrayType& phases, const std::vector<ebsdlib::LaueOps::Pointer>& phaseOps, int32 numPhases, MaskArrayType* goodVoxels,
                              Float32ArrayType& fzQuats, const std::atomic_bool& shouldCancel, std::atomic_int32_t& warningCount, const std::function<void(usize)>& reportProgress)
  : m_Quats(quats)
  , m_CellPhases(phases)
  , m_PhaseOps(phaseOps)
  , m_NumPhases(numPhases)
  , m_GoodVoxels(goodVoxels)
  , m_FZQuats(fzQuats)
  , m_ShouldCancel(shouldCancel)
  , m_WarningCount(warningCount)
  , m_ReportProgress(reportProgress)
  {
  }

  ~GenerateFZQuatsAbstractImpl() = default;

  GenerateFZQuatsAbstractImpl(const GenerateFZQuatsAbstractImpl&) = default;
  GenerateFZQuatsAbstractImpl(GenerateFZQuatsAbstractImpl&&) noexcept = default;
  GenerateFZQuatsAbstractImpl& operator=(const GenerateFZQuatsAbstractImpl&) = delete;
  GenerateFZQuatsAbstractImpl& operator=(GenerateFZQuatsAbstractImpl&&) noexcept = delete;

  void convert(usize start, usize end) const
  {
    for(usize chunkStart = start; chunkStart < end;)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const usize chunkEnd = chunkStart + std::min(k_ProgressChunkTuples, end - chunkStart);
      for(usize tupleIndex = chunkStart; tupleIndex < chunkEnd; tupleIndex++)
      {
        const int32 phase = m_CellPhases[tupleIndex];
        bool generateFZQuat = true;
        if(m_GoodVoxels != nullptr)
        {
          generateFZQuat = static_cast<bool>((*m_GoodVoxels)[tupleIndex]);
        }

        if(phase >= m_NumPhases)
        {
          m_WarningCount++;
        }

        const usize quaternionIndex = tupleIndex * k_QuaternionComponents;
        m_FZQuats[quaternionIndex] = 0.0F;
        m_FZQuats[quaternionIndex + 1] = 0.0F;
        m_FZQuats[quaternionIndex + 2] = 0.0F;
        m_FZQuats[quaternionIndex + 3] = 0.0F;

        if(phase < m_NumPhases && generateFZQuat && m_PhaseOps[phase] != nullptr)
        {
          ebsdlib::QuatD quat(m_Quats[quaternionIndex], m_Quats[quaternionIndex + 1], m_Quats[quaternionIndex + 2], m_Quats[quaternionIndex + 3]);
          quat = m_PhaseOps[phase]->getFZQuat(quat);
          m_FZQuats[quaternionIndex] = static_cast<float32>(quat.x());
          m_FZQuats[quaternionIndex + 1] = static_cast<float32>(quat.y());
          m_FZQuats[quaternionIndex + 2] = static_cast<float32>(quat.z());
          m_FZQuats[quaternionIndex + 3] = static_cast<float32>(quat.w());
        }
      }
      m_ReportProgress(chunkEnd - chunkStart);
      chunkStart = chunkEnd;
    }
  }

  void operator()(const Range& range) const
  {
    convert(range.min(), range.max());
  }

private:
  Float32ArrayType& m_Quats;
  Int32ArrayType& m_CellPhases;
  const std::vector<ebsdlib::LaueOps::Pointer>& m_PhaseOps;
  int32 m_NumPhases = 0;
  MaskArrayType* m_GoodVoxels = nullptr;
  Float32ArrayType& m_FZQuats;
  const std::atomic_bool& m_ShouldCancel;
  std::atomic_int32_t& m_WarningCount;
  std::function<void(usize)> m_ReportProgress;
};

/**
 * @class GenerateFZQuatsContiguousImpl
 * @brief Parallel worker using raw pointers from contiguous in-memory DataStores.
 * @tparam MaskType Specifies the mask value type.
 *
 * Direct pointers remove DataArray and virtual DataStore access from the tuple
 * loop. This is not a generic DataArray or DataStore concurrency guarantee.
 */
template <typename MaskType>
class GenerateFZQuatsContiguousImpl
{
public:
  GenerateFZQuatsContiguousImpl(const float32* quats, const int32* phases, const std::vector<ebsdlib::LaueOps::Pointer>& phaseOps, int32 numPhases, const MaskType* goodVoxels, float32* fzQuats,
                                const std::atomic_bool& shouldCancel, std::atomic_int32_t& warningCount, const std::function<void(usize)>& reportProgress)
  : m_Quats(quats)
  , m_CellPhases(phases)
  , m_PhaseOps(phaseOps)
  , m_NumPhases(numPhases)
  , m_GoodVoxels(goodVoxels)
  , m_FZQuats(fzQuats)
  , m_ShouldCancel(shouldCancel)
  , m_WarningCount(warningCount)
  , m_ReportProgress(reportProgress)
  {
  }

  void operator()(const Range& range) const
  {
    for(usize chunkStart = range.min(); chunkStart < range.max();)
    {
      if(m_ShouldCancel)
      {
        return;
      }
      const usize chunkEnd = chunkStart + std::min(k_ProgressChunkTuples, range.max() - chunkStart);
      for(usize tupleIndex = chunkStart; tupleIndex < chunkEnd; tupleIndex++)
      {
        const int32 phase = m_CellPhases[tupleIndex];
        const bool generateFZQuat = m_GoodVoxels == nullptr || static_cast<bool>(m_GoodVoxels[tupleIndex]);
        if(phase >= m_NumPhases)
        {
          m_WarningCount++;
        }

        const usize quaternionIndex = tupleIndex * k_QuaternionComponents;
        m_FZQuats[quaternionIndex] = 0.0F;
        m_FZQuats[quaternionIndex + 1] = 0.0F;
        m_FZQuats[quaternionIndex + 2] = 0.0F;
        m_FZQuats[quaternionIndex + 3] = 0.0F;

        if(phase < m_NumPhases && generateFZQuat && m_PhaseOps[phase] != nullptr)
        {
          ebsdlib::QuatD quat(m_Quats[quaternionIndex], m_Quats[quaternionIndex + 1], m_Quats[quaternionIndex + 2], m_Quats[quaternionIndex + 3]);
          quat = m_PhaseOps[phase]->getFZQuat(quat);
          m_FZQuats[quaternionIndex] = static_cast<float32>(quat.x());
          m_FZQuats[quaternionIndex + 1] = static_cast<float32>(quat.y());
          m_FZQuats[quaternionIndex + 2] = static_cast<float32>(quat.z());
          m_FZQuats[quaternionIndex + 3] = static_cast<float32>(quat.w());
        }
      }
      m_ReportProgress(chunkEnd - chunkStart);
      chunkStart = chunkEnd;
    }
  }

private:
  const float32* m_Quats = nullptr;
  const int32* m_CellPhases = nullptr;
  const std::vector<ebsdlib::LaueOps::Pointer>& m_PhaseOps;
  int32 m_NumPhases = 0;
  const MaskType* m_GoodVoxels = nullptr;
  float32* m_FZQuats = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  std::atomic_int32_t& m_WarningCount;
  std::function<void(usize)> m_ReportProgress;
};

/**
 * @class ComputeFZQuaternionsDirect
 * @brief Uses direct access for in-memory arrays.
 *
 * Symmetry operators are resolved once per phase. requireArraysInMemory()
 * disables parallel scheduling when a listed array is not in-memory.
 */
class ComputeFZQuaternionsDirect
{
public:
  ComputeFZQuaternionsDirect(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ComputeFZQuaternionsInputValues* inputValues)
  : m_DataStructure(dataStructure)
  , m_InputValues(inputValues)
  , m_ShouldCancel(shouldCancel)
  , m_MessageHandler(messageHandler)
  {
  }

  Result<> operator()()
  {
    auto& phaseArray = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
    auto& quatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path);
    auto& crystalStructuresArray = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
    IDataArray* maskArrayPtr = m_DataStructure.getDataAs<IDataArray>(m_InputValues->mask_array_path);
    auto& fzQuatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path.replaceName(m_InputValues->output_fz_quats_array_name));

    std::atomic_int32_t warningCount = 0;
    const int32 numPhases = static_cast<int32>(RequireTupleCount(crystalStructuresArray.getNumberOfTuples()));
    const std::vector<ebsdlib::LaueOps::Pointer> orientationOps = ebsdlib::LaueOps::GetAllOrientationOps();
    std::vector<ebsdlib::LaueOps::Pointer> phaseOps(static_cast<usize>(numPhases));
    for(int32 phase = 0; phase < numPhases; phase++)
    {
      const uint32 crystalStructure = crystalStructuresArray[phase];
      if(crystalStructure < ebsdlib::CrystalStructure::LaueGroupEnd)
      {
        phaseOps[phase] = orientationOps[crystalStructure];
      }
    }

    IParallelAlgorithm::AlgorithmArraysType algorithmArrays = {&phaseArray, &quatArray, &crystalStructuresArray, &fzQuatArray};
    if(m_InputValues->use_mask)
    {
      algorithmArrays.push_back(maskArrayPtr);
    }

    ParallelDataAlgorithm dataAlgorithm;
    dataAlgorithm.setRange(0ULL, RequireTupleCount(quatArray.getNumberOfTuples()));
    dataAlgorithm.requireArraysInMemory(algorithmArrays);

    if(m_InputValues->use_mask)
    {
      if(maskArrayPtr->getDataType() == DataType::boolean)
      {
        auto* goodVoxelsArrayPtr = m_DataStructure.getDataAs<BoolArrayType>(m_InputValues->mask_array_path);
        if(Result<> result = executeWithMaskType(dataAlgorithm, quatArray, phaseArray, phaseOps, numPhases, goodVoxelsArrayPtr, fzQuatArray, warningCount); result.invalid())
        {
          return result;
        }
      }
      else if(maskArrayPtr->getDataType() == DataType::uint8)
      {
        auto* goodVoxelsArrayPtr = m_DataStructure.getDataAs<UInt8ArrayType>(m_InputValues->mask_array_path);
        if(Result<> result = executeWithMaskType(dataAlgorithm, quatArray, phaseArray, phaseOps, numPhases, goodVoxelsArrayPtr, fzQuatArray, warningCount); result.invalid())
        {
          return result;
        }
      }
      else if(maskArrayPtr->getDataType() == DataType::int8)
      {
        auto* goodVoxelsArrayPtr = m_DataStructure.getDataAs<Int8ArrayType>(m_InputValues->mask_array_path);
        if(Result<> result = executeWithMaskType(dataAlgorithm, quatArray, phaseArray, phaseOps, numPhases, goodVoxelsArrayPtr, fzQuatArray, warningCount); result.invalid())
        {
          return result;
        }
      }
    }
    else
    {
      if(Result<> result = executeWithMaskType<int8>(dataAlgorithm, quatArray, phaseArray, phaseOps, numPhases, nullptr, fzQuatArray, warningCount); result.invalid())
      {
        return result;
      }
    }

    return CreatePhaseErrorResult(numPhases, warningCount.load());
  }

private:
  template <typename MaskType>
  Result<> executeWithMaskType(ParallelDataAlgorithm& dataAlgorithm, Float32ArrayType& quatArray, Int32ArrayType& phaseArray, const std::vector<ebsdlib::LaueOps::Pointer>& phaseOps, int32 numPhases,
                               DataArray<MaskType>* maskArray, Float32ArrayType& fzQuatArray, std::atomic_int32_t& warningCount) const
  {
    const auto& cellPhasesStoreRef = phaseArray.getDataStoreRef();
    const auto* maskStoreRefPtr = maskArray == nullptr ? nullptr : &maskArray->getDataStoreRef();
    ThrottledMessageHandler progressThrottle(m_MessageHandler);
    auto totalTuplesResult = ResolveTupleCount(phaseArray.getNumberOfTuples(), phaseArray.getName());
    if(totalTuplesResult.invalid())
    {
      return ConvertResult(std::move(totalTuplesResult));
    }
    const usize totalTuples = totalTuplesResult.value();
    m_MessageHandler.sendInfoMessage("Validating Quaternion Phases");
    progressThrottle.reset(totalTuples, "Validating Quaternion Phases");
    for(usize tupleIdx = 0; tupleIdx < totalTuples; tupleIdx++)
    {
      if(tupleIdx % k_ProgressChunkTuples == 0)
      {
        if(m_ShouldCancel)
        {
          return {};
        }
        progressThrottle.updatePercent(tupleIdx);
      }
      const bool generateFzQuat = maskStoreRefPtr == nullptr || static_cast<bool>((*maskStoreRefPtr)[tupleIdx]);
      const int32 currentPhaseIdx = cellPhasesStoreRef[tupleIdx];
      if(generateFzQuat && currentPhaseIdx < 0)
      {
        return MakeErrorResult(-49009, fmt::format("Cell Phases array '{}' has value {} at tuple index {}. Valid enabled Phase indices are in [0, {}).",
                                                   m_InputValues->cell_phases_array_path.toString(), currentPhaseIdx, tupleIdx, numPhases));
      }
    }

    m_MessageHandler.sendInfoMessage("Computing Fundamental Zone Quaternions");
    progressThrottle.reset(totalTuples, "Computing Fundamental Zone Quaternions");
    std::mutex progressMutex;
    const auto sendThreadSafeProgress = [&progressThrottle, &progressMutex](usize count) {
      const std::lock_guard<std::mutex> guard(progressMutex);
      progressThrottle.incrementPercent(count);
    };

    const auto* quatStorePtr = dynamic_cast<const DataStore<float32>*>(&quatArray.getDataStoreRef());
    const auto* phaseStorePtr = dynamic_cast<const DataStore<int32>*>(&phaseArray.getDataStoreRef());
    auto* fzQuatStorePtr = dynamic_cast<DataStore<float32>*>(&fzQuatArray.getDataStoreRef());
    const auto* maskStorePtr = maskArray == nullptr ? nullptr : dynamic_cast<const DataStore<MaskType>*>(&maskArray->getDataStoreRef());

    const bool hasContiguousMask = maskArray == nullptr || maskStorePtr != nullptr;
    if(quatStorePtr != nullptr && phaseStorePtr != nullptr && fzQuatStorePtr != nullptr && hasContiguousMask)
    {
      const MaskType* maskDataPtr = maskStorePtr == nullptr ? nullptr : maskStorePtr->data();
      dataAlgorithm.execute(GenerateFZQuatsContiguousImpl<MaskType>(quatStorePtr->data(), phaseStorePtr->data(), phaseOps, numPhases, maskDataPtr, fzQuatStorePtr->data(), m_ShouldCancel, warningCount,
                                                                    sendThreadSafeProgress));
      return {};
    }

    dataAlgorithm.execute(GenerateFZQuatsAbstractImpl<DataArray<MaskType>>(quatArray, phaseArray, phaseOps, numPhases, maskArray, fzQuatArray, m_ShouldCancel, warningCount, sendThreadSafeProgress));
    return {};
  }

  DataStructure& m_DataStructure;
  const ComputeFZQuaternionsInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

/**
 * @class ComputeFZQuaternionsScanline
 * @brief Processes cell arrays through fixed-size bulk buffers.
 *
 * All DataStore I/O occurs outside the tuple loop. Crystal structures stay
 * local, while cell data remains bounded to one reusable chunk.
 */
class ComputeFZQuaternionsScanline
{
public:
  ComputeFZQuaternionsScanline(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ComputeFZQuaternionsInputValues* inputValues)
  : m_DataStructure(dataStructure)
  , m_InputValues(inputValues)
  , m_ShouldCancel(shouldCancel)
  , m_MessageHandler(messageHandler)
  {
  }

  Result<> operator()()
  {
    if(m_InputValues->use_mask)
    {
      const auto& maskArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->mask_array_path);
      if(maskArray.getDataType() == DataType::boolean)
      {
        return executeWithMaskType<bool>();
      }
      if(maskArray.getDataType() == DataType::uint8)
      {
        return executeWithMaskType<uint8>();
      }
      if(maskArray.getDataType() == DataType::int8)
      {
        return executeWithMaskType<int8>();
      }

      // Legacy behavior treats an unsupported mask type as a no-op.
      return {};
    }

    return executeWithMaskType<uint8>();
  }

private:
  template <typename MaskType>
  Result<> executeWithMaskType()
  {
    const auto& phaseArray = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
    const auto& quatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path);
    const auto& crystalStructuresArray = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
    auto& fzQuatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path.replaceName(m_InputValues->output_fz_quats_array_name));

    auto totalTuplesResult = ResolveTupleCount(quatArray.getNumberOfTuples(), quatArray.getName());
    if(totalTuplesResult.invalid())
    {
      return ConvertResult(std::move(totalTuplesResult));
    }
    const usize totalTuples = totalTuplesResult.value();
    const int32 numPhases = static_cast<int32>(RequireTupleCount(crystalStructuresArray.getNumberOfTuples()));

    std::vector<uint32> crystalStructures(static_cast<usize>(numPhases));
    if(Result<> result = crystalStructuresArray.getDataStoreRef().copyIntoBuffer(0, nonstd::span<uint32>(crystalStructures.data(), crystalStructures.size())); result.invalid())
    {
      return result;
    }

    const auto& phaseStore = phaseArray.getDataStoreRef();
    const auto& quatStore = quatArray.getDataStoreRef();
    auto& fzQuatStore = fzQuatArray.getDataStoreRef();

    const AbstractDataStore<MaskType>* maskStorePtr = nullptr;
    if(m_InputValues->use_mask)
    {
      const auto& maskArray = m_DataStructure.getDataRefAs<DataArray<MaskType>>(m_InputValues->mask_array_path);
      maskStorePtr = &maskArray.getDataStoreRef();
    }

    std::vector<ebsdlib::LaueOps::Pointer> ops = ebsdlib::LaueOps::GetAllOrientationOps();
    auto quatBuffer = std::make_unique<float32[]>(k_ChunkTuples * k_QuaternionComponents);
    auto phaseBuffer = std::make_unique<int32[]>(k_ChunkTuples);
    auto outputBuffer = std::make_unique<float32[]>(k_ChunkTuples * k_QuaternionComponents);
    std::unique_ptr<MaskType[]> maskBuffer;
    if(maskStorePtr != nullptr)
    {
      maskBuffer = std::make_unique<MaskType[]>(k_ChunkTuples);
    }

    ThrottledMessageHandler progressThrottle(m_MessageHandler);
    m_MessageHandler.sendInfoMessage("Computing Fundamental Zone Quaternions");
    progressThrottle.reset(totalTuples, "Computing Fundamental Zone Quaternions");
    int32 warningCount = 0;
    for(usize offset = 0; offset < totalTuples; offset += k_ChunkTuples)
    {
      if(m_ShouldCancel)
      {
        return {};
      }

      const usize count = std::min(k_ChunkTuples, totalTuples - offset);
      if(Result<> result = quatStore.copyIntoBuffer(offset * k_QuaternionComponents, nonstd::span<float32>(quatBuffer.get(), count * k_QuaternionComponents)); result.invalid())
      {
        return result;
      }
      if(Result<> result = phaseStore.copyIntoBuffer(offset, nonstd::span<int32>(phaseBuffer.get(), count)); result.invalid())
      {
        return result;
      }
      if(maskStorePtr != nullptr)
      {
        if(Result<> result = maskStorePtr->copyIntoBuffer(offset, nonstd::span<MaskType>(maskBuffer.get(), count)); result.invalid())
        {
          return result;
        }
      }

      for(usize tupleIndex = 0; tupleIndex < count; tupleIndex++)
      {
        const usize quaternionIndex = tupleIndex * k_QuaternionComponents;
        outputBuffer[quaternionIndex] = 0.0F;
        outputBuffer[quaternionIndex + 1] = 0.0F;
        outputBuffer[quaternionIndex + 2] = 0.0F;
        outputBuffer[quaternionIndex + 3] = 0.0F;

        const int32 phase = phaseBuffer[tupleIndex];
        const bool generateFZQuat = maskStorePtr == nullptr || static_cast<bool>(maskBuffer[tupleIndex]);
        if(generateFZQuat && phase < 0)
        {
          return MakeErrorResult(-49009, fmt::format("Cell Phases array '{}' has value {} at tuple index {}. Valid enabled Phase indices are in [0, {}).",
                                                     m_InputValues->cell_phases_array_path.toString(), phase, offset + tupleIndex, numPhases));
        }
        if(phase >= numPhases)
        {
          warningCount++;
        }

        if(phase < numPhases && generateFZQuat && crystalStructures[phase] < ebsdlib::CrystalStructure::LaueGroupEnd)
        {
          ebsdlib::QuatD quat(quatBuffer[quaternionIndex], quatBuffer[quaternionIndex + 1], quatBuffer[quaternionIndex + 2], quatBuffer[quaternionIndex + 3]);
          const int32 crystalStructure = static_cast<int32>(crystalStructures[phase]);
          quat = ops[crystalStructure]->getFZQuat(quat);
          outputBuffer[quaternionIndex] = static_cast<float32>(quat.x());
          outputBuffer[quaternionIndex + 1] = static_cast<float32>(quat.y());
          outputBuffer[quaternionIndex + 2] = static_cast<float32>(quat.z());
          outputBuffer[quaternionIndex + 3] = static_cast<float32>(quat.w());
        }
      }

      if(Result<> result = fzQuatStore.copyFromBuffer(offset * k_QuaternionComponents, nonstd::span<const float32>(outputBuffer.get(), count * k_QuaternionComponents)); result.invalid())
      {
        return result;
      }
      progressThrottle.incrementPercent(count);
    }

    return CreatePhaseErrorResult(numPhases, warningCount);
  }

  DataStructure& m_DataStructure;
  const ComputeFZQuaternionsInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};
} // namespace

ComputeFZQuaternions::ComputeFZQuaternions(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeFZQuaternionsInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

Result<> ComputeFZQuaternions::operator()()
{
  const auto& phaseArray = m_DataStructure.getDataRefAs<Int32ArrayType>(m_InputValues->cell_phases_array_path);
  const auto& quatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path);
  const auto& crystalStructuresArray = m_DataStructure.getDataRefAs<UInt32ArrayType>(m_InputValues->crystal_structures_array_path);
  const auto& fzQuatArray = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->input_quats_array_path.replaceName(m_InputValues->output_fz_quats_array_name));

  if(m_InputValues->use_mask)
  {
    const auto& maskArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->mask_array_path);
    return DispatchAlgorithm<ComputeFZQuaternionsDirect, ComputeFZQuaternionsScanline>({&phaseArray, &quatArray, &crystalStructuresArray, &maskArray, &fzQuatArray}, m_DataStructure, m_MessageHandler,
                                                                                       m_ShouldCancel, m_InputValues);
  }

  return DispatchAlgorithm<ComputeFZQuaternionsDirect, ComputeFZQuaternionsScanline>({&phaseArray, &quatArray, &crystalStructuresArray, &fzQuatArray}, m_DataStructure, m_MessageHandler,
                                                                                     m_ShouldCancel, m_InputValues);
}
