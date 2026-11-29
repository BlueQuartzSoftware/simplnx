#pragma once

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ImageProcessing/AxisProjectionEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/BoxNeighborhoodEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ContourEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/FiniteDifferenceEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/HistogramEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/PointwiseEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/StreamingStatistics.hpp"

#include <array>
#include <atomic>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::image_processing
{
namespace detail
{
template <template <class> class OutTypeMap, class OperationT>
struct PointwiseExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  const OperationT& operation;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    using U = OutTypeMap<T>;
    const auto& inputStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outputStore = data_structure.getDataRefAs<DataArray<U>>(output_array_path).getDataStoreRef();
    auto mapOp = operation.template makeMapOp<T, U>();
    return ApplyPointwise<T, U>(inputStore, outputStore, mapOp, should_cancel, message_handler);
  }
};

template <template <class> class OutTypeMap, class OperationT>
struct TwoPassExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  const OperationT& operation;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    using U = OutTypeMap<T>;
    const auto& inputStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outputStore = data_structure.getDataRefAs<DataArray<U>>(output_array_path).getDataStoreRef();

    Result<ArrayStatistics<T>> statsResult = [&]() {
      if constexpr(requires { operation.template computeStatistics<T>(inputStore, should_cancel); })
      {
        return operation.template computeStatistics<T>(inputStore, should_cancel);
      }
      else
      {
        return ComputeArrayStatistics<T>(inputStore, should_cancel);
      }
    }();
    if(statsResult.invalid())
    {
      return {nonstd::make_unexpected(std::move(statsResult.errors()))};
    }
    if(should_cancel)
    {
      return {};
    }
    const ArrayStatistics<T>& stats = statsResult.value();

    if(Result<> validation = operation.template validate<T>(stats); validation.invalid())
    {
      return validation;
    }
    auto mapOp = operation.template makeMapOp<T, U>(stats);
    return ApplyPointwise<T, U>(inputStore, outputStore, mapOp, should_cancel, message_handler);
  }
};

template <class OperationT>
struct BoxNeighborhoodExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  std::array<usize, 3> radius{};
  const OperationT& operation;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    const auto& inputStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outputStore = data_structure.getDataRefAs<DataArray<T>>(output_array_path).getDataStoreRef();
    auto reduceFn = operation.template makeReduceOp<T>();
    return ApplyBoxNeighborhood<T>(inputStore, outputStore, dims, radius, reduceFn, should_cancel, message_handler);
  }
};

template <class PredicateFactoryT>
struct ContourExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  const std::vector<SEOffset>& neighbor_offsets;
  const PredicateFactoryT& predicate_factory;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    // Output type == input type (SameAsInput). The factory casts the Float64 fg/bg parameters to the integer
    // element type here; the caller's preflight guard has already rejected non-finite/out-of-range values, so
    // the narrowing conversion is well-defined.
    const auto& inStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outStore = data_structure.getDataRefAs<DataArray<T>>(output_array_path).getDataStoreRef();
    const auto predicate = predicate_factory.template make<T>();
    return ApplyContour<T>(inStore, outStore, dims, neighbor_offsets, predicate, should_cancel, message_handler);
  }
};

template <template <class> class OutTypeMap, class OperationT>
struct HistogramExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  const OperationT& operation;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    using U = OutTypeMap<T>; // Otsu uses AlwaysUInt8Type (a uint8 label image); generalized like the other façade helpers.
    const auto& inStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outStore = data_structure.getDataRefAs<DataArray<U>>(output_array_path).getDataStoreRef();

    Result<Histogram> hist = [&]() -> Result<Histogram> {
      if constexpr(std::is_integral_v<T>)
      {
        return ComputeIntegralHistogram<T>(inStore, operation.num_bins, should_cancel);
      }
      else
      {
        // Only min/max feed the histogram range below, so the parallel min/max reduction replaces the full
        // (mean/variance-computing) statistics pass.
        Result<ArrayMinMax<T>> stats = ComputeArrayMinMax<T>(inStore, should_cancel);
        if(stats.invalid())
        {
          return {nonstd::make_unexpected(std::move(stats.errors()))};
        }
        if(should_cancel)
        {
          return {};
        }
        return ComputeHistogram<T>(inStore, operation.num_bins, static_cast<float64>(stats.value().min), static_cast<float64>(stats.value().max), should_cancel);
      }
    }();
    if(hist.invalid())
    {
      return {nonstd::make_unexpected(std::move(hist.errors()))};
    }
    if(should_cancel)
    {
      return {};
    }

    const std::vector<float64> thresholds = OtsuMultipleThresholds(hist.value(), operation.num_thresholds, operation.valley_emphasis, operation.return_bin_midpoint);
    auto classifyOp = operation.template makeClassifyOp<T, U>(thresholds);
    return ApplyPointwise<T, U>(inStore, outStore, classifyOp, should_cancel, message_handler);
  }
};

template <template <class> class OutTypeMap, class ReduceFn>
struct AxisProjectionExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  usize proj_dim{};
  const ReduceFn& reduce;
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    // Output element type is the input type mapped through OutTypeMap (T for Max; a float for Mean/Sum/...).
    // Must match the type PreflightAxisProjection<OutTypeMap> allocated, or the getDataRefAs below throws.
    using U = OutTypeMap<T>;
    const auto& inputStore = data_structure.getDataRefAs<DataArray<T>>(input_array_path).getDataStoreRef();
    auto& outputStore = data_structure.getDataRefAs<DataArray<U>>(output_array_path).getDataStoreRef();
    return ApplyAxisProjection<T, U, ReduceFn>(inputStore, outputStore, dims, proj_dim, reduce, should_cancel, message_handler);
  }
};

/**
 * @struct FiniteDifferenceExecuteFn
 * @brief Selects the typed stores for the finite-difference filters and identifies their paths when a transfer fails.
 * @tparam F Per-filter update functor.
 * @tparam CheckedOutput Whether to check the final numeric conversion.
 * @tparam ReportConversion Reports the completed conversion counts when CheckedOutput is enabled.
 */
template <class F, bool CheckedOutput, auto ReportConversion>
struct FiniteDifferenceExecuteFn
{
  DataStructure& data_structure;
  const DataPath& input_array_path;
  const DataPath& output_array_path;
  SizeVec3Type dims;
  FloatVec3Type spacing;
  F fn;
  float64 time_step{};
  uint32 number_of_iterations{};
  const std::atomic_bool& should_cancel;
  const IFilter::MessageHandler& message_handler;

  template <class T>
  Result<> operator()() const
  {
    const auto& inArray = data_structure.getDataRefAs<DataArray<T>>(input_array_path);
    auto& outArray = data_structure.getDataRefAs<DataArray<T>>(output_array_path);
    return ApplyFiniteDifference<T, F, CheckedOutput, ReportConversion>(inArray.getDataStoreRef(), outArray.getDataStoreRef(), dims, spacing, fn, time_step, number_of_iterations, should_cancel,
                                                                        message_handler, k_FiniteDifference2DResidentLimit, {&input_array_path, &output_array_path});
  }
};

} // namespace detail

/**
 * @brief Execute for a pointwise image filter. Dispatches over the numeric element types via the
 *        core `ExecuteDataFunctionNoBool` helper (no duplicated switch), builds the per-type map
 *        operation from @p operation, and runs the pointwise engine. Single-implementation:
 *        identical code path in-core and OOC.
 *
 * @p operation must expose `template <class T, class U> auto makeMapOp() const` returning a callable
 *   `U(T)`.
 */
template <class TypeSetPolicy = AllNumeric, template <class> class OutTypeMap = SameAsInputType, class OperationT>
Result<> ExecuteImageFilter(DataStructure& dataStructure, const DataPath& inputArrayPath, const DataPath& outputArrayPath, const OperationT& operation, const std::atomic_bool& shouldCancel,
                            const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  detail::PointwiseExecuteFn<OutTypeMap, OperationT> executeFn{dataStructure, inputArrayPath, outputArrayPath, operation, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/**
 * @brief Two-pass execute: computes ArrayStatistics<T> over the input, lets the operation validate the
 *        stats and build a per-pixel map from them, then runs the pointwise engine. Single-implementation
 *        (both passes stream via bulk I/O). @p operation must expose
 *        `template <class T> Result<> validate(const ArrayStatistics<T>&) const` and
 *        `template <class T, class U> auto makeMapOp(const ArrayStatistics<T>&) const`.
 *        An operation
 * that needs only a subset of the statistics may also provide a `computeStatistics<T>` member
 *        returning `Result<ArrayStatistics<T>>`; otherwise the full statistics pass is used.
 */
template <class TypeSetPolicy = AllNumeric, template <class> class OutTypeMap = SameAsInputType, class OperationT>
Result<> ExecuteTwoPassImageFilter(DataStructure& dataStructure, const DataPath& inputArrayPath, const DataPath& outputArrayPath, const OperationT& operation, const std::atomic_bool& shouldCancel,
                                   const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  detail::TwoPassExecuteFn<OutTypeMap, OperationT> executeFn{dataStructure, inputArrayPath, outputArrayPath, operation, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/**
 * @brief Execute for a scalar box-neighborhood filter (output type == input type). Dispatches on element
 *        type and runs the box-neighborhood engine with a per-type reduce produced by @p operation
 *        (`template <class T> auto makeReduceOp() const` returning `T(nonstd::span<T>)`).
 */
template <class TypeSetPolicy = AllNumeric, class OperationT>
Result<> ExecuteBoxNeighborhoodImageFilter(DataStructure& dataStructure, const DataPath& inputArrayPath, const DataPath& imageGeomPath, const DataPath& outputArrayPath,
                                           const std::array<usize, 3>& radius, const OperationT& operation, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  detail::BoxNeighborhoodExecuteFn<OperationT> executeFn{dataStructure, inputArrayPath, outputArrayPath, dims, radius, operation, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/**
 * @brief Execute for a radius-1 local-neighbor CONTOUR filter (e.g. Binary Contour). Reads the input dims from
 *        the ImageGeom, builds the connectivity neighbor offsets from @p fullyConnected (Cross for face /
 *        Box for full connectivity, center excluded; see @ref MakeContourNeighborOffsets), dispatches on the
 *        input element type via @p TypeSetPolicy (IntegerOnly by default -- contour is defined on integer label
 *        images), resolves the in/out stores, and runs the contour engine (@ref ApplyContour). Output type ==
 *        input type (SameAsInputType). Single-implementation: the same Z-slab streaming path in-core and OOC.
 *
 * @p predicateFactory is a small factory object exposing `template <class T> auto make() const` that returns
 * the per-element-type contour predicate (e.g. @ref BinaryContourPredicateFactory). Passing a factory rather
 * than a bare predicate lets the façade dispatch over every integer element type while keeping the per-voxel
 * predicate typed (the same idiom the pointwise/box-neighborhood façades use with their `operation` object).
 * The factory casts any Float64 foreground/background parameter to the integer element type; the caller MUST
 * have validated those against the element type's range at preflight (see @ref ValidateBinaryFgBgInRange) so
 * the narrowing conversion is well-defined. A later Label contour filter reuses this façade with its own
 * factory. Unlike the binary morphology façade there is NO boundary handling and NO binary-input safeguard:
 * the contour predicate passes any non-foreground voxel through unchanged, so it is ITK-faithful on any input.
 */
template <class TypeSetPolicy = IntegerOnly, class PredicateFactoryT>
Result<> ExecuteContourImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath, bool fullyConnected,
                                   const PredicateFactoryT& predicateFactory, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const std::vector<SEOffset> neighborOffsets = MakeContourNeighborOffsets(fullyConnected);
  detail::ContourExecuteFn<PredicateFactoryT> executeFn{dataStructure, inputArrayPath, outputArrayPath, dims, neighborOffsets, predicateFactory, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/// @brief Executes a histogram-driven classification filter such as multi-Otsu thresholding.
/// @details Integral inputs fuse range and exact-frequency discovery into one bounded scan when their observed span
/// is at most 65,535. Wider integral ranges use the completed range plus a second histogram scan. Floating-point
/// inputs retain separate streaming statistics and histogram scans. Derived thresholds feed the pointwise engine.
/// The same bounded implementation serves in-core and out-of-core stores.
/// @tparam OutTypeMap Maps each input type to the output type. The default creates a uint8 label image.
/// @tparam OperationT Exposes the histogram and threshold settings plus a typed classification-operation factory.
template <class TypeSetPolicy = AllNumeric, template <class> class OutTypeMap = AlwaysUInt8Type, class OperationT>
Result<> ExecuteHistogramImageFilter(DataStructure& dataStructure, const DataPath& inputArrayPath, const DataPath& outputArrayPath, const OperationT& operation, const std::atomic_bool& shouldCancel,
                                     const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  detail::HistogramExecuteFn<OutTypeMap, OperationT> executeFn{dataStructure, inputArrayPath, outputArrayPath, operation, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/**
 * @brief Execute for an axis-projection filter. Reads the input dims from the ImageGeom, resolves the
 *        input/output stores, dispatches on the input element type via @p TypeSetPolicy (ProjectionScalar's
 *        4 types uint8/int16/uint16/float32 by default), and runs the
 *        axis-projection engine with the supplied reduce functor. The output element type is the input type
 *        mapped through @p OutTypeMap (SameAsInputType for Max/Min/Median/Binary; a fixed float map for
 *        Mean/StdDev/Sum) -- this MUST be the same OutTypeMap passed to PreflightAxisProjection, or the
 *        resolved output store type will not match what was allocated. @p TypeSetPolicy must dispatch every
 *        element type the selection parameter accepts. The same implementation runs on each store type.
 *
 * @p outputArrayPath is the array's location DURING execute; for an in-place run that is the temporary
 *   geometry created by PreflightAxisProjection (see ProjectionOutputArrayPath), which the deferred swap
 *   renames to the original geometry afterward. @p imageGeomPath is always the ORIGINAL geometry (still
 *   intact during executeImpl), so the full input dims are read from it.
 */
template <class TypeSetPolicy = ProjectionScalar, template <class> class OutTypeMap = SameAsInputType, class ReduceFn>
Result<> ExecuteAxisProjectionImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath, usize projDim,
                                          const ReduceFn& reduce, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  detail::AxisProjectionExecuteFn<OutTypeMap, ReduceFn> executeFn{dataStructure, inputArrayPath, outputArrayPath, dims, projDim, reduce, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

/**
 * @brief Dispatches a scalar image to the streaming finite-difference driver. Output has the input scalar type.
 * @pre Preflight validated the scalar input and the update functor's control values.
 * @tparam F Per-filter update functor.
 * @tparam TypeSetPolicy Supported input scalar types.
 * @tparam CheckedOutput Whether to check the final numeric conversion.
 * @tparam ReportConversion Receives terminal conversion counts and transfer diagnostics for checked output.
 * @param dataStructure Contains the geometry, input and output.
 * @param imageGeomPath Path of the image geometry.
 * @param inputArrayPath Path of the scalar input array.
 * @param outputArrayPath Path of the preallocated output array.
 * @param fn Update functor with the filter settings.
 * @param timeStep Interval between updates.
 * @param numberOfIterations Number of Jacobi updates.
 * @param shouldCancel Caller-owned cancellation flag.
 * @param messageHandler Receives progress messages.
 * @return Execution diagnostics, including warnings from completed transfers.
 */
template <class F, class TypeSetPolicy, bool CheckedOutput = false, auto ReportConversion = nullptr>
Result<> ExecuteFiniteDifferenceImageFilter(DataStructure& dataStructure, const DataPath& imageGeomPath, const DataPath& inputArrayPath, const DataPath& outputArrayPath, F fn, float64 timeStep,
                                            uint32 numberOfIterations, const std::atomic_bool& shouldCancel, const IFilter::MessageHandler& messageHandler)
{
  const auto& inputArray = dataStructure.getDataRefAs<IDataArray>(inputArrayPath);
  const DataType inputType = inputArray.getDataType();
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(imageGeomPath);
  const SizeVec3Type dims = imageGeom.getDimensions();
  const FloatVec3Type spacing = imageGeom.getSpacing();
  detail::FiniteDifferenceExecuteFn<F, CheckedOutput, ReportConversion> executeFn{dataStructure, inputArrayPath, outputArrayPath,    dims,         spacing,
                                                                                  std::move(fn), timeStep,       numberOfIterations, shouldCancel, messageHandler};
  return TypeSetPolicy::Dispatch(inputType, executeFn);
}

} // namespace nx::core::image_processing
