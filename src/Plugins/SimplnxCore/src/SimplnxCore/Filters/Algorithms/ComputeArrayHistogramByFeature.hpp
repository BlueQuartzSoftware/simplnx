#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include <optional>

namespace nx::core
{
/**
 * @struct ComputeArrayHistogramByFeatureInputValues
 * @brief Defines per-feature histogram inputs, outputs, range, mask, and feature IDs.
 */
struct SIMPLNXCORE_EXPORT ComputeArrayHistogramByFeatureInputValues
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
  DataPath feature_ids_array_path;
  bool use_mask{};
  DataPath mask_array_path;
};

/**
 * @class ComputeArrayHistogramByFeature
 * @brief Computes per-feature histograms, bin ranges, most-populated bins, and
 * optional modal-bin ranges for each numeric array. Every eligible component contributes.
 * @details Automatic ranges include both native extrema. Custom upper limits are
 * exclusive. ID zero and empty rows retain zero counts and empty mode lists.
 * Numeric stores use bounded bulk transfers. Large populations and exact mode
 * reductions use sorted feature groups with a bounded merge fallback.
 */
class SIMPLNXCORE_EXPORT ComputeArrayHistogramByFeature
{
public:
  /**
   * @brief Initializes per-feature histogram calculation.
   * @param dataStructure Provides source, feature, mask, and output arrays.
   * @param msgHandler Receives phase progress.
   * @param shouldCancel Signals cancellation between bounded passes.
   * @param inputValues Defines histogram, feature, and output settings.
   * @pre All arguments outlive this executor.
   */
  ComputeArrayHistogramByFeature(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, ComputeArrayHistogramByFeatureInputValues* inputValues);
  ~ComputeArrayHistogramByFeature() noexcept;

  ComputeArrayHistogramByFeature(const ComputeArrayHistogramByFeature&) = delete;
  ComputeArrayHistogramByFeature(ComputeArrayHistogramByFeature&&) noexcept = delete;
  ComputeArrayHistogramByFeature& operator=(const ComputeArrayHistogramByFeature&) = delete;
  ComputeArrayHistogramByFeature& operator=(ComputeArrayHistogramByFeature&&) noexcept = delete;

  /**
   * @brief Discovers feature count and computes each selected array.
   * @return Validation, storage, external-sort, or fallback reduction errors.
   *
   * @pre The filter has validated tuple counts and parameters and created matching output stores.
   * @details Dispatch includes every participant. Failure or cancellation can leave partial results.
   */
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeArrayHistogramByFeatureInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
  ThrottledMessageHandler m_Throttle;
};
} // namespace nx::core
