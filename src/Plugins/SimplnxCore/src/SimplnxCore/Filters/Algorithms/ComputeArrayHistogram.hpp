#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"

namespace nx::core
{
/**
 * @struct ComputeArrayHistogramInputValues
 * @brief Defines histogram ranges, inputs, outputs, mask, and modal-range options.
 */
struct SIMPLNXCORE_EXPORT ComputeArrayHistogramInputValues
{
  bool user_defined_range = false;
  int32 number_of_bins = 0;
  float64 min_range = 0.0;
  float64 max_range = 0.0;
  MultiArraySelectionParameter::ValueType selected_array_paths;
  MultiArraySelectionParameter::ValueType created_bin_range_data_paths;
  MultiArraySelectionParameter::ValueType created_histogram_counts_data_paths;
  MultiArraySelectionParameter::ValueType created_bin_most_populated_data_paths;
  std::optional<MultiArraySelectionParameter::ValueType> created_bin_modal_ranges_data_paths;
  std::optional<DataPath> mask_path;
};

/**
 * @class ComputeArrayHistogram
 * @brief Counts finite values from selected tuples in uniform bins.
 *
 * Automatic bounds include the maximum in the last bin. An automatic constant
 * goes in bin zero. Custom ranges include the lower bound and exclude the upper
 * bound. Counts and the first winning index and count use UInt64.
 * Counting and both modal paths use the same prepared classifier. Interior
 * starts use the stored Float64 edge, except that Int64 and UInt64 boundaries
 * outside [-2^53, 2^53] use the exact boundary before rounding. Each tied
 * in-range mode contributes its stored pair in ascending native value order.
 *
 * Input and mask reads use sequential 65,536-value pages. For Int8 and UInt8,
 * one pass records native frequencies for both range selection and counting.
 * The resident modal calculation stores one count per distinct finite value.
 * The external merge sort can require two temporary files proportional to the
 * selected value count.
 * The filter reports cancellation after the algorithm stops. Temporary files
 * are removed on exit. Failure or cancellation can leave partial outputs,
 * including earlier arrays, completed pages and some modal pairs.
 */
class SIMPLNXCORE_EXPORT ComputeArrayHistogram
{
public:
  /**
   * @brief Initializes histogram calculation.
   * @param dataStructure Provides source, mask, and output arrays.
   * @param msgHandler Receives overflow messages.
   * @param shouldCancel Signals cancellation between pages and sort passes.
   * @param inputValues Defines histogram and output settings.
   * @pre All arguments outlive this executor.
   */
  ComputeArrayHistogram(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, ComputeArrayHistogramInputValues* inputValues);
  ~ComputeArrayHistogram() noexcept = default;

  ComputeArrayHistogram(const ComputeArrayHistogram&) = delete;
  ComputeArrayHistogram(ComputeArrayHistogram&&) noexcept = delete;
  ComputeArrayHistogram& operator=(const ComputeArrayHistogram&) = delete;
  ComputeArrayHistogram& operator=(ComputeArrayHistogram&&) noexcept = delete;

  /**
   * @brief Computes each selected array in input order.
   * @return Range, mask, bulk-I/O, temporary-file, or modal-sort errors.
   * @pre Output-path collections match input count.
   * @pre NumberOfBins is at least one and mask type is Bool or UInt8.
   * @pre The mask has component shape {1} and one tuple per tuple of each input array.
   * @pre Custom bounds are finite with Min Value strictly below Max Value.
   */
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeArrayHistogramInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};
} // namespace nx::core
