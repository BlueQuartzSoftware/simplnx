#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ThrottledMessageHandler.hpp"

#include <mutex>

namespace nx::core
{

/**
 * @struct ComputeArrayStatisticsInputValues
 * @brief Defines requested statistics, grouping, mask, ranges, and output paths.
 */
struct SIMPLNXCORE_EXPORT ComputeArrayStatisticsInputValues
{
  ChoicesParameter::ValueType range_type{};
  VectorInt32ParameterType::ValueType range;
  bool find_length{};
  bool find_min{};
  bool find_max{};
  bool find_mean{};
  bool find_median{};
  bool find_mode{};
  bool find_std_deviation{};
  bool find_summation{};
  bool use_mask{};
  bool compute_by_index{};
  bool standardize_data{};
  bool find_num_unique_values{};
  DataPath selected_array_path;
  DataPath feature_ids_array_path;
  DataPath mask_array_path;
  DataPath destination_attribute_matrix;
  DataPath bin_counts_array_name;
  DataPath bin_ranges_array_name;
  DataPath most_populated_bin_array_name;
  DataPath modal_bin_array_name;
  DataPath feature_has_data_array_name;
  DataPath length_array_name;
  DataPath minimum_array_name;
  DataPath maximum_array_name;
  DataPath mean_array_name;
  DataPath median_array_name;
  DataPath mode_array_name;
  DataPath std_deviation_array_name;
  DataPath summation_array_name;
  DataPath standardized_array_name;
  DataPath num_unique_values_name;
  DataPath feature_id_map_array_path;
};

/**
 * @class ComputeArrayStatistics
 * @brief Computes selected statistics for a scalar array.
 *
 * Available measures include length, range, mean, median, mode, standard
 * deviation, summation, and unique count. Feature or ensemble IDs can group the
 * calculation.
 *
 * Whole-array reductions use the same arithmetic for all stores. Resident values are read in place.
 * Disk-backed inputs use pages sized from a working-memory grant. Workers count small integer and
 * Boolean values in histograms or compute partial moments that merge in fixed block order.
 * Wide values use a separate pass for median, mode or unique count. Mixed and disk-backed
 * runs use an external sort when available and bounded repeated scans otherwise.
 * Grouped requests keep separate resident and bounded implementations.
 */
class SIMPLNXCORE_EXPORT ComputeArrayStatistics
{
public:
  static constexpr int32 k_ModeRequiresInteger = -57211;

  /**
   * @brief Initializes array-statistics calculation.
   * @param dataStructure Owns all inputs and precreated outputs.
   * @param msgHandler Receives phase progress from the bounded implementation.
   * @param shouldCancel Checked between bounded pages and expensive reduction passes.
   * @param inputValues Defines requested calculations and paths.
   * @pre All arguments outlive this executor.
   */
  ComputeArrayStatistics(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, ComputeArrayStatisticsInputValues* inputValues);
  ~ComputeArrayStatistics() noexcept;

  ComputeArrayStatistics(const ComputeArrayStatistics&) = delete;
  ComputeArrayStatistics(ComputeArrayStatistics&&) noexcept = delete;
  ComputeArrayStatistics& operator=(const ComputeArrayStatistics&) = delete;
  ComputeArrayStatistics& operator=(ComputeArrayStatistics&&) noexcept = delete;

  /**
   * @enum FeatureIdRangeControls
   * @brief Selects feature-ID range handling.
   *
   * Numeric values are sequence-dependent and must remain stable.
   */
  enum FeatureIdRangeControls : uint8
  {
    None = 0,
    IgnoreZero = 1,
    ShrinkToFit = 2,
    PaddedCustomRange = 3,
    CustomRange = 4
  };

  /**
   * @brief Resolves the requested feature layout and dispatches the resident or
   * bounded algorithm according to the participating stores.
   * @return The first validation, storage, or reduction error; cancellation is
   * reported as a valid early return consistent with filter execution.
   */
  Result<> operator()();

  /**
   * @brief Resets aggregate feature-statistics progress before workers start.
   * @param totalWork Total feature-tuple scans and feature finalizations.
   */
  void resetProgress(usize totalWork);

  /**
   * @brief Adds completed work under the progress mutex.
   * @param completedWork Completed feature-tuple scans or feature finalizations.
   */
  void sendThreadSafeProgressMessage(usize completedWork);

  /**
   * @brief Thread-safe guaranteed status message. Safe to call from the parallel range workers.
   * @param message
   */
  void sendThreadSafeInfoMessage(const std::string& message);

private:
  DataStructure& m_DataStructure;
  const ComputeArrayStatisticsInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
  mutable std::mutex m_ProgressMessageMutex;
  ThrottledMessageHandler m_Throttle;
};

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
/**
 * @struct ComputeArrayStatisticsScanWitness
 * @brief Counts the parallel page dispatches of the whole-array bounded statistics engines.
 *
 * Each count increments once for each page that the calling thread gives to the parallel block loop.
 * A test uses the counts to tell which engine ran. They count dispatches, not threads, so they do not show that
 * blocks ran concurrently.
 */
struct SIMPLNXCORE_EXPORT ComputeArrayStatisticsScanWitness
{
  usize histogram_slots = 0;           ///< Independent value histograms used by the last histogram scan.
  usize histogram_pages = 0;           ///< Pages reduced into value histograms (bool and 8/16-bit input).
  usize moment_pages = 0;              ///< Pages reduced into count, extrema, and sum partials.
  usize deviation_pages = 0;           ///< Pages reduced into squared-difference partials.
  usize standardize_pages = 0;         ///< Pages transformed into standardized values.
  usize largest_standardize_piece = 0; ///< Most tuples in one standardization piece.
  bool has_statistics = false;         ///< The last reduction returned complete statistics rather than cancellation or failure.
};

/**
 * @brief Overrides the page size of the whole-array bounded statistics engines.
 * @param pageBytes Page byte budget over every buffer that one page reads, or 0 to restore the production size.
 *
 * This is a plugin `*ForTesting` seam. Its storage is in ComputeArrayStatistics.cpp, so the plugin library and
 * its test executable share one value on every platform. A header-inline seam would give each module its own copy.
 * A reduction page is never smaller than one block.
 */
SIMPLNXCORE_EXPORT void SetComputeArrayStatisticsPageBytesForTesting(usize pageBytes);

/**
 * @brief Overrides the block size of the whole-array bounded statistics engines.
 * @param blockTuples Tuples in one parallel block, or 0 to restore the production size.
 *
 * This is a plugin `*ForTesting` seam with the storage rule of SetComputeArrayStatisticsPageBytesForTesting().
 */
SIMPLNXCORE_EXPORT void SetComputeArrayStatisticsBlockTuplesForTesting(usize blockTuples);

/**
 * @brief Returns the parallel page dispatch counts since the last reset.
 * @return Current counts.
 */
SIMPLNXCORE_EXPORT ComputeArrayStatisticsScanWitness GetComputeArrayStatisticsScanWitnessForTesting();

/**
 * @brief Sets every parallel page dispatch count to 0.
 */
SIMPLNXCORE_EXPORT void ResetComputeArrayStatisticsScanWitnessForTesting();
#endif

} // namespace nx::core
