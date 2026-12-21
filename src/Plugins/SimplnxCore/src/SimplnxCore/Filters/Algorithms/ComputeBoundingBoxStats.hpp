#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"

namespace nx::core
{
/**
 * @struct ComputeBoundingBoxStatsInputValues
 * @brief Collects the selected statistics and DataStructure paths.
 *
 * Filter preflight creates the requested output objects. The executor assumes
 * that each selected path has the type and tuple count required by the filter.
 */
struct SIMPLNXCORE_EXPORT ComputeBoundingBoxStatsInputValues
{
  // Options
  bool calculate_length{};
  bool calculate_min{};
  bool calculate_max{};
  bool calculate_summation{};
  bool calculate_mean{};
  bool calculate_median{};
  bool calculate_mode{};
  bool calculate_num_unique_values{};
  bool calculate_std_dev{};

  // Input
  DataPath geometry_path;
  DataPath unified_path;
  DataPath input_path;

  // Output
  DataPath bounds_has_data_path;
  DataPath length_path;
  DataPath min_path;
  DataPath max_path;
  DataPath summation_path;
  DataPath mean_path;
  DataPath median_path;
  DataPath mode_path;
  DataPath num_unique_values_path;
  DataPath std_dev_path;
};

/**
 * @class ComputeBoundingBoxStats
 * @brief Dispatches bounding-box statistics to a storage-specific implementation.
 *
 * The dispatcher normally selects the scanline implementation when the input
 * array or unified bounds use out-of-core storage. This separation keeps the
 * fast direct traversal for in-memory data and avoids per-voxel store I/O for
 * out-of-core data. Algorithm override settings can force either path.
 */
class SIMPLNXCORE_EXPORT ComputeBoundingBoxStats
{
public:
  /**
   * @brief Initializes the bounding-box statistics dispatcher.
   * @param dataStructure Contains the geometry, arrays, and outputs.
   * @param mesgHandler Supplies the common algorithm message interface.
   * @param shouldCancel Signals cancellation to the scanline path.
   * @param inputValues Selects statistics and identifies required paths.
   * @pre All arguments outlive this executor.
   */
  ComputeBoundingBoxStats(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeBoundingBoxStatsInputValues* inputValues);
  ~ComputeBoundingBoxStats() noexcept = default;

  ComputeBoundingBoxStats(const ComputeBoundingBoxStats&) = delete;
  ComputeBoundingBoxStats(ComputeBoundingBoxStats&&) noexcept = delete;
  ComputeBoundingBoxStats& operator=(const ComputeBoundingBoxStats&) = delete;
  ComputeBoundingBoxStats& operator=(ComputeBoundingBoxStats&&) noexcept = delete;

  /**
   * @enum OutputDataType
   * @brief Identifies the bounding-box input layout.
   */
  enum OutputDataType : uint8
  {
    Split = 0,  ///< Uses separate minimum and maximum arrays.
    Unified = 1 ///< Uses one six-component bounds array.
  };

  /**
   * @brief Computes the selected statistics for each bounding box.
   * @return Success, or an input, storage, or temporary-file error.
   *
   * Both paths check for cancellation and return success when cancelled.
   * Cancellation does not undo results already written to the output arrays.
   *
   * Both paths accumulate Int64 inputs exactly until the next addition
   * would overflow, then use compensated Float64. Other inputs use Float64.
   * The mean and population standard deviation use the Float64 sum.
   * Each requested result is converted independently to Float32 for storage.
   */
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeBoundingBoxStatsInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};
} // namespace nx::core
