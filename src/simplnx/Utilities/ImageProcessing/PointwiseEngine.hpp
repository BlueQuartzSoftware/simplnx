#pragma once

#include "simplnx/Common/Range.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageTransferResult.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <fmt/format.h>
#include <nonstd/span.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#include <string_view>
#include <type_traits>

namespace nx::core::image_processing
{
namespace detail
{
inline constexpr usize k_PointwiseTargetScratchBytes = 64ULL * 1024 * 1024;

struct PointwiseEndpointLayout
{
  IDataStore::StoreType store_type = IDataStore::StoreType::InMemory;
  const ShapeType& tuple_shape;
  usize num_components = 0;
  std::string_view name;
  enum class Access : uint8
  {
    Read,
    Write
  } access = Access::Read;
};

struct PointwiseBatchPlan
{
  usize batch_values = 0;
  usize total_batches = 0;
  usize alignment_values = 0;
  bool used_mismatched_layout_fallback = false;
};

struct PointwiseExecutionOptions
{
  usize target_scratch_bytes = k_PointwiseTargetScratchBytes;
  bool force_buffered = false;
};

inline bool CheckedMultiply(usize left, usize right, usize& product) noexcept
{
  if(left != 0 && right > std::numeric_limits<usize>::max() / left)
  {
    return false;
  }
  product = left * right;
  return true;
}

/**
 * @brief Plans a bounded pointwise batch in flat values. Each out-of-core endpoint contributes
 *        a full trailing-dimensional slab alignment: number of components for rank-one stores,
 *        or number of components times tupleShape[1..] for higher-rank stores. Checked LCM combines
 *        differing endpoint layouts while it remains bounded by the target or one endpoint slab.
 *        A larger common alignment falls back to the OOC writer's slab (or the largest endpoint slab
 *        when there is no OOC writer), keeping allocation bounded and output writes rectangular.
 */
inline Result<PointwiseBatchPlan> MakePointwiseBatchPlan(usize totalValues, usize targetValues, std::initializer_list<PointwiseEndpointLayout> endpoints)
{
  if(totalValues == 0)
  {
    return {PointwiseBatchPlan{}};
  }

  targetValues = std::max<usize>(1, targetValues);
  usize combinedAlignment = 1;
  usize largestEndpointAlignment = 1;
  usize writerAlignment = 0;
  bool combinedAlignmentOverflow = false;
  for(const PointwiseEndpointLayout& endpoint : endpoints)
  {
    if(endpoint.store_type != IDataStore::StoreType::OutOfCore)
    {
      continue;
    }
    if(endpoint.num_components == 0)
    {
      return MakeErrorResult<PointwiseBatchPlan>(-8690, fmt::format("Pointwise operation {} out-of-core store has zero components for {} total values.", endpoint.name, totalValues));
    }
    if(endpoint.tuple_shape.empty())
    {
      return MakeErrorResult<PointwiseBatchPlan>(-8691, fmt::format("Pointwise operation {} out-of-core store has an empty tuple shape for {} total values.", endpoint.name, totalValues));
    }

    usize tupleValues = 1;
    usize slabValues = endpoint.num_components;
    for(usize dimensionIndex = 0; dimensionIndex < endpoint.tuple_shape.size(); ++dimensionIndex)
    {
      const usize dimension = endpoint.tuple_shape[dimensionIndex];
      if(dimension == 0)
      {
        return MakeErrorResult<PointwiseBatchPlan>(-8692,
                                                   fmt::format("Pointwise operation {} out-of-core store tuple dimension {} is zero for {} total values.", endpoint.name, dimensionIndex, totalValues));
      }
      usize nextTupleValues = 0;
      if(!CheckedMultiply(tupleValues, dimension, nextTupleValues))
      {
        return MakeErrorResult<PointwiseBatchPlan>(
            -8693, fmt::format("Pointwise operation {} out-of-core tuple shape overflows while multiplying dimension {} (value {}).", endpoint.name, dimensionIndex, dimension));
      }
      tupleValues = nextTupleValues;

      if(dimensionIndex > 0)
      {
        usize nextSlabValues = 0;
        if(!CheckedMultiply(slabValues, dimension, nextSlabValues))
        {
          return MakeErrorResult<PointwiseBatchPlan>(
              -8694, fmt::format("Pointwise operation {} out-of-core slab alignment overflows while multiplying dimension {} (value {}).", endpoint.name, dimensionIndex, dimension));
        }
        slabValues = nextSlabValues;
      }
    }

    usize layoutValues = 0;
    if(!CheckedMultiply(tupleValues, endpoint.num_components, layoutValues))
    {
      return MakeErrorResult<PointwiseBatchPlan>(
          -8695, fmt::format("Pointwise operation {} out-of-core layout overflows for {} tuples and {} components.", endpoint.name, tupleValues, endpoint.num_components));
    }
    if(layoutValues != totalValues)
    {
      return MakeErrorResult<PointwiseBatchPlan>(
          -8696, fmt::format("Pointwise operation {} out-of-core layout contains {} values, but the operation contains {} values.", endpoint.name, layoutValues, totalValues));
    }
    if(slabValues == 0 || totalValues % slabValues != 0)
    {
      return MakeErrorResult<PointwiseBatchPlan>(
          -8697, fmt::format("Pointwise operation {} out-of-core slab alignment ({}) does not divide the total value count ({}).", endpoint.name, slabValues, totalValues));
    }

    largestEndpointAlignment = std::max(largestEndpointAlignment, slabValues);
    if(endpoint.access == PointwiseEndpointLayout::Access::Write)
    {
      writerAlignment = std::max(writerAlignment, slabValues);
    }

    if(!combinedAlignmentOverflow)
    {
      const usize divisor = std::gcd(combinedAlignment, slabValues);
      const usize reducedAlignment = combinedAlignment / divisor;
      usize nextAlignment = 0;
      if(!CheckedMultiply(reducedAlignment, slabValues, nextAlignment))
      {
        combinedAlignmentOverflow = true;
      }
      else
      {
        combinedAlignment = nextAlignment;
      }
    }
  }

  const usize alignmentBound = std::max(targetValues, largestEndpointAlignment);
  const bool useFallback = combinedAlignmentOverflow || combinedAlignment > alignmentBound;
  const usize fallbackAlignment = writerAlignment != 0 ? writerAlignment : largestEndpointAlignment;
  const usize selectedAlignment = useFallback ? fallbackAlignment : combinedAlignment;
  if(selectedAlignment == 0 || totalValues % selectedAlignment != 0)
  {
    return MakeErrorResult<PointwiseBatchPlan>(-8698,
                                               fmt::format("Pointwise operation selected out-of-core slab alignment ({}) does not divide the total value count ({}).", selectedAlignment, totalValues));
  }

  const usize batchValues = std::min(totalValues, targetValues >= selectedAlignment ? (targetValues / selectedAlignment) * selectedAlignment : selectedAlignment);
  const usize totalBatches = totalValues / batchValues + static_cast<usize>((totalValues % batchValues) != 0);
  return {PointwiseBatchPlan{.batch_values = batchValues, .total_batches = totalBatches, .alignment_values = selectedAlignment, .used_mismatched_layout_fallback = useFallback}};
}

template <class T, class U, class MapOpT>
struct PointwiseMapBody
{
  const T* input_buffer;
  U* output_buffer;
  const MapOpT& map_op;
  const std::atomic_bool& should_cancel;

  void operator()(const Range& range) const
  {
    constexpr usize k_CancelCheckValues = 65536;
    usize blockStart = range.min();
    while(blockStart < range.max())
    {
      if(should_cancel)
      {
        return;
      }
      const usize blockEnd = blockStart + std::min(k_CancelCheckValues, range.max() - blockStart);
      for(usize i = blockStart; i < blockEnd; ++i)
      {
        output_buffer[i] = map_op(input_buffer[i]);
      }
      blockStart = blockEnd;
    }
  }
};

template <class T, class U, class MapOpT>
Result<> ApplyPointwiseImpl(const AbstractDataStore<T>& inputStore, AbstractDataStore<U>& outputStore, const MapOpT& mapOp, const std::atomic_bool& shouldCancel,
                            const IFilter::MessageHandler& messageHandler, const PointwiseExecutionOptions& options)
{
  const usize totalValues = inputStore.getSize();
  if(outputStore.getSize() != totalValues)
  {
    return MakeErrorResult(-8355, fmt::format("Pointwise operation input and output store sizes must match. Input size: {}; output size: {}.", totalValues, outputStore.getSize()));
  }

  const auto* inMemoryInputStorePtr = dynamic_cast<const DataStore<T>*>(&inputStore);
  auto* inMemoryOutputStorePtr = dynamic_cast<DataStore<U>*>(&outputStore);
  // Test stores derived from DataStore can report a different store type to exercise buffered transfers.
  if(!options.force_buffered && inputStore.getStoreType() == IDataStore::StoreType::InMemory && outputStore.getStoreType() == IDataStore::StoreType::InMemory && inMemoryInputStorePtr != nullptr &&
     inMemoryOutputStorePtr != nullptr)
  {
    if(shouldCancel)
    {
      return {};
    }

    // Resident DataStore endpoints provide contiguous storage. Obtain the views before entering TBB so workers
    // never call a DataStore method; they only read immutable input memory and write disjoint output values. Any OOC
    // or other abstract store takes the buffered path below.
    const nonstd::span<const T> inputSpan = inMemoryInputStorePtr->createSpan();
    nonstd::span<U> outputSpan = inMemoryOutputStorePtr->createSpan();
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, totalValues);
    messageHandler.sendInfoMessage("Applying resident pointwise operation");
    ThrottledMessageHandler progressThrottle(messageHandler);
    progressThrottle.reset(totalValues, "Applying pointwise operation");
    std::mutex progressMutex;
    const auto sendThreadSafeProgress = [&](usize delta) {
      const std::lock_guard<std::mutex> guard(progressMutex);
      progressThrottle.incrementPercent(delta);
    };
    const PointwiseMapBody<T, U, MapOpT> body{inputSpan.data(), outputSpan.data(), mapOp, shouldCancel};
    parallelAlgorithm.execute([&](const Range& range) {
      constexpr usize k_ProgressBatchValues = 65536;
      for(usize begin = range.min(); begin < range.max();)
      {
        const usize end = begin + std::min(k_ProgressBatchValues, range.max() - begin);
        body(Range(begin, end));
        if(shouldCancel)
        {
          return;
        }
        sendThreadSafeProgress(end - begin);
        begin = end;
      }
    });
    return {};
  }

  if(totalValues == 0 || shouldCancel)
  {
    return {};
  }

  constexpr usize k_BytesPerValue = std::is_same_v<T, U> ? sizeof(T) : sizeof(T) + sizeof(U);
  const usize targetValues = std::max<usize>(1, options.target_scratch_bytes / k_BytesPerValue);
  Result<PointwiseBatchPlan> planResult =
      MakePointwiseBatchPlan(totalValues, targetValues,
                             {{inputStore.getStoreType(), inputStore.getTupleShape().requireDimensions(), inputStore.getNumberOfComponents(), "input"},
                              {outputStore.getStoreType(), outputStore.getTupleShape().requireDimensions(), outputStore.getNumberOfComponents(), "output", PointwiseEndpointLayout::Access::Write}});
  if(planResult.invalid())
  {
    return ConvertResult(std::move(planResult));
  }
  const PointwiseBatchPlan& plan = planResult.value();

  messageHandler.sendInfoMessage("Applying buffered pointwise operation");
  ThrottledMessageHandler progressThrottle(messageHandler);
  progressThrottle.reset(plan.total_batches, "Applying pointwise operation");

  auto inputBuffer = std::make_unique_for_overwrite<T[]>(plan.batch_values);
  std::unique_ptr<U[]> outputBuffer;
  U* mappedBufferPtr = nullptr;
  if constexpr(std::is_same_v<T, U>)
  {
    mappedBufferPtr = inputBuffer.get();
  }
  else
  {
    outputBuffer = std::make_unique_for_overwrite<U[]>(plan.batch_values);
    mappedBufferPtr = outputBuffer.get();
  }
  Result<> status;
  for(usize start = 0; start < totalValues;)
  {
    if(shouldCancel)
    {
      return status;
    }
    const usize count = std::min(plan.batch_values, totalValues - start);
    AccumulateTransferResult(status, inputStore.copyIntoBuffer(start, nonstd::span<T>(inputBuffer.get(), count)));
    if(status.invalid() || shouldCancel)
    {
      return status;
    }
    ParallelDataAlgorithm parallelAlgorithm;
    parallelAlgorithm.setRange(0, count);
    parallelAlgorithm.execute(PointwiseMapBody<T, U, MapOpT>{inputBuffer.get(), mappedBufferPtr, mapOp, shouldCancel});
    if(shouldCancel)
    {
      return status;
    }
    AccumulateTransferResult(status, outputStore.copyFromBuffer(start, nonstd::span<const U>(mappedBufferPtr, count)));
    if(status.invalid())
    {
      return status;
    }
    progressThrottle.incrementPercent(1, 1);
    start += count;
  }

  return status;
}
} // namespace detail

/**
 * @brief Applies a per-value map to a contiguous pair of resident stores or to bounded CPU buffers.
 * @tparam T Input value type.
 * @tparam U Output value type.
 * @tparam MapOpT Callable that maps one input to one output.
 * @param inputStore Store to read.
 * @param outputStore Destination with the same value count as the input.
 * @param mapOp Operation applied independently to each value. Workers can call it concurrently.
 * @param shouldCancel Requests cancellation between blocks and before a buffered write.
 * @param messageHandler Receives progress for the operation.
 * @return Transfer warnings in order, including warnings before cancellation or a failed read or write.
 *
 * The buffered path uses serial store transfers and parallel computation on owned memory. Its combined scratch target is 64 MiB.
 * Batches use a bounded common alignment of complete trailing-dimensional slabs when possible.
 * If the common alignment exceeds the bound, the output slab determines alignment. The input store then handles the reads.
 * At least one selected alignment unit is needed even when its size exceeds the target.
 */
template <class T, class U, class MapOpT>
Result<> ApplyPointwise(const AbstractDataStore<T>& inputStore, AbstractDataStore<U>& outputStore, const MapOpT& mapOp, const std::atomic_bool& shouldCancel,
                        const IFilter::MessageHandler& messageHandler)
{
  return detail::ApplyPointwiseImpl(inputStore, outputStore, mapOp, shouldCancel, messageHandler, {});
}
} // namespace nx::core::image_processing
