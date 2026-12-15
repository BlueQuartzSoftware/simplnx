#include "CombineAttributeArrays.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

#include <nonstd/span.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <type_traits>
#include <vector>

using namespace nx::core;

namespace
{
/// Bounds transient storage while keeping bulk transfers large enough to amortize OOC I/O.
constexpr usize k_ChunkValues = 65536;

// Color-table normalization uses exact integer differences and handles very wide finite ranges.
// For a nonfinite sample or bound, equal bounds give zero. Otherwise, the normalization formula uses Float64 intermediates.
template <typename T>
float64 NormalizeComponent(T value, T low, T high)
{
  if constexpr(std::is_floating_point_v<T>)
  {
    if(!std::isfinite(value) || !std::isfinite(low) || !std::isfinite(high))
    {
      return low == high ? 0.0 : (static_cast<float64>(value) - low) / (static_cast<float64>(high) - low);
    }
  }
  return color_table_utilities::NormalizeValue(value, low, high);
}

/**
 * @struct CombineAttributeArraysImpl
 * @brief Combines one runtime-selected DataArray type through bounded bulk datastore transfers.
 */
template <bool Normalize>
struct CombineAttributeArraysImpl
{
  template <typename DataType>
  Result<> operator()(const std::vector<const IDataArray*>& inputArraysVec, IDataArray& outputArray, const std::atomic_bool& shouldCancel)
  {
    constexpr auto k_OutputType = CombineAttributeArrays::GetOutputType(GetDataType<DataType>(), Normalize);
    using OutputType = std::conditional_t<k_OutputType == nx::core::DataType::float32, float32, DataType>;
    using InputArrayType = DataArray<DataType>;
    using InputDataStoreType = AbstractDataStore<DataType>;
    auto* outputStorePtr = outputArray.getIDataStoreAs<AbstractDataStore<OutputType>>();
    if(outputStorePtr == nullptr)
    {
      return MakeErrorResult(-66008,
                             fmt::format("Combined array '{}' must have type {} for the selected normalization setting.", outputArray.getName(), DataTypeToString(GetDataType<OutputType>()).view()));
    }
    const usize numArrays = inputArraysVec.size();
    std::vector<const InputArrayType*> inputArrays;
    inputArrays.reserve(numArrays);
    std::vector<usize> componentCounts;
    componentCounts.reserve(numArrays);
    std::vector<usize> componentOffsets;
    componentOffsets.reserve(numArrays);

    usize maxInputComponents = 0;
    usize componentOffset = 0;
    for(const IDataArray* inputArrayObjectPtr : inputArraysVec)
    {
      const auto* inputArrayPtr = dynamic_cast<const InputArrayType*>(inputArrayObjectPtr);
      const usize componentCount = inputArrayPtr->getNumberOfComponents();
      inputArrays.push_back(inputArrayPtr);
      componentCounts.push_back(componentCount);
      componentOffsets.push_back(componentOffset);
      componentOffset += componentCount;
      maxInputComponents = std::max(maxInputComponents, componentCount);
    }

    const usize numTuples = inputArrays[0]->getNumberOfTuples();
    const usize stackedDims = outputStorePtr->getNumberOfComponents();
    const usize tuplesPerChunk = std::max<usize>(1, k_ChunkValues / std::max<usize>(1, stackedDims));
    auto inputBuffer = std::make_unique<DataType[]>(tuplesPerChunk * maxInputComponents);
    auto outputBuffer = std::make_unique<OutputType[]>(tuplesPerChunk * stackedDims);

    std::unique_ptr<DataType[]> maxValues;
    std::unique_ptr<DataType[]> minValues;

    if constexpr(Normalize)
    {
      maxValues = std::make_unique<DataType[]>(stackedDims);
      minValues = std::make_unique<DataType[]>(stackedDims);
      std::fill_n(maxValues.get(), stackedDims, std::numeric_limits<DataType>::lowest());
      std::fill_n(minValues.get(), stackedDims, std::numeric_limits<DataType>::max());

      for(usize i = 0; i < numArrays; i++)
      {
        const InputDataStoreType& inputDataStore = inputArrays[i]->getDataStoreRef();
        const usize numComps = componentCounts[i];
        const usize arrayOffset = componentOffsets[i];
        for(usize tupleOffset = 0; tupleOffset < numTuples; tupleOffset += tuplesPerChunk)
        {
          if(shouldCancel)
          {
            return {};
          }

          const usize tupleCount = std::min(tuplesPerChunk, numTuples - tupleOffset);
          auto readResult = inputDataStore.copyIntoBuffer(tupleOffset * numComps, nonstd::span<DataType>(inputBuffer.get(), tupleCount * numComps));
          if(readResult.invalid())
          {
            return readResult;
          }

          // Preserve tuple and component traversal order. NaN values do not
          // update either bound through these ordered comparisons.
          for(usize tupleIndex = 0; tupleIndex < tupleCount; tupleIndex++)
          {
            for(usize compIndex = 0; compIndex < numComps; compIndex++)
            {
              const DataType value = inputBuffer[tupleIndex * numComps + compIndex];
              const usize outputCompIndex = arrayOffset + compIndex;
              if(value > maxValues[outputCompIndex])
              {
                maxValues[outputCompIndex] = value;
              }
              if(value < minValues[outputCompIndex])
              {
                minValues[outputCompIndex] = value;
              }
            }
          }
        }
      }
    }

    for(usize tupleOffset = 0; tupleOffset < numTuples; tupleOffset += tuplesPerChunk)
    {
      if(shouldCancel)
      {
        return {};
      }

      const usize tupleCount = std::min(tuplesPerChunk, numTuples - tupleOffset);
      for(usize arrayIndex = 0; arrayIndex < numArrays; arrayIndex++)
      {
        const InputDataStoreType& inputDataStore = inputArrays[arrayIndex]->getDataStoreRef();
        const usize numComps = componentCounts[arrayIndex];
        const usize arrayOffset = componentOffsets[arrayIndex];
        auto readResult = inputDataStore.copyIntoBuffer(tupleOffset * numComps, nonstd::span<DataType>(inputBuffer.get(), tupleCount * numComps));
        if(readResult.invalid())
        {
          return readResult;
        }

        for(usize tupleIndex = 0; tupleIndex < tupleCount; tupleIndex++)
        {
          for(usize compIndex = 0; compIndex < numComps; compIndex++)
          {
            const usize outputCompIndex = arrayOffset + compIndex;
            const DataType value = inputBuffer[tupleIndex * numComps + compIndex];
            if constexpr(Normalize)
            {
              outputBuffer[stackedDims * tupleIndex + outputCompIndex] = static_cast<OutputType>(NormalizeComponent(value, minValues[outputCompIndex], maxValues[outputCompIndex]));
            }
            else
            {
              outputBuffer[stackedDims * tupleIndex + outputCompIndex] = value;
            }
          }
        }
      }

      auto writeResult = outputStorePtr->copyFromBuffer(tupleOffset * stackedDims, nonstd::span<const OutputType>(outputBuffer.get(), tupleCount * stackedDims));
      if(writeResult.invalid())
      {
        return writeResult;
      }
    }

    return {};
  }
};

} // namespace

CombineAttributeArrays::CombineAttributeArrays(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel,
                                               CombineAttributeArraysInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

const std::atomic_bool& CombineAttributeArrays::getCancel()
{
  return m_ShouldCancel;
}

Result<> CombineAttributeArrays::operator()()
{
  if(m_ShouldCancel)
  {
    return {};
  }
  std::vector<const IDataArray*> inputArrays;
  for(const auto& dataPath : m_InputValues->selected_data_array_paths)
  {
    inputArrays.push_back(&m_DataStructure.getDataRefAs<IDataArray>(dataPath));
  }
  if(inputArrays.empty())
  {
    return MakeWarningVoidResult(1, "No arrays were selected to combine.");
  }
  auto& outputArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->stacked_data_array_path);
  const auto inputType = inputArrays.front()->getDataType();
  if(m_InputValues->normalize_data)
  {
    return ExecuteDataFunction(CombineAttributeArraysImpl<true>{}, inputType, inputArrays, outputArray, m_ShouldCancel);
  }
  return ExecuteDataFunction(CombineAttributeArraysImpl<false>{}, inputType, inputArrays, outputArray, m_ShouldCancel);
}
