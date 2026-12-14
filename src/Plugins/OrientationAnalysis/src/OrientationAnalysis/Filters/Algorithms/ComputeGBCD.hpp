#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"

namespace nx::core
{

/**
 * @struct SizeGBCD
 * @brief Stores GBCD bin dimensions and triangle scratch data.
 *
 * Scratch storage scales with one triangle chunk and its symmetry
 * representations.
 */
struct SizeGBCD
{
  /// Uses the five bin dimensions and hemisphere count validated in preflight.
  SizeGBCD(usize faceChunkSize, usize numMisoReps, float32 gbcdRes, const ShapeType& componentShape);

  /// Returns the first bin of a phase in the full histogram, which can exceed the 32-bit per-phase limit.
  static constexpr usize PhaseOffset(usize phase, usize binsPerPhase)
  {
    return phase * binsPerPhase;
  }

  void initializeBinsWithValue(int32 value);

  std::vector<float32> m_gbcd_deltas;
  std::vector<float32> m_gbcd_limits;
  std::vector<int32> m_gbcd_sizes;
  std::vector<int32> m_gbcd_bins;
  std::vector<bool> m_gbcd_hemi_check;

  usize m_face_chunk_size;
  usize m_num_miso_reps;
};

/**
 * @struct ComputeGBCDInputValues
 * @brief Identifies GBCD inputs.
 *
 * GBCDRes is in degrees.
 */
struct ORIENTATIONANALYSIS_EXPORT ComputeGBCDInputValues
{
  float32 gbcd_res{};
  DataPath triangle_geometry_path;
  DataPath surface_mesh_face_labels_array_path;
  DataPath surface_mesh_face_normals_array_path;
  DataPath surface_mesh_face_areas_array_path;
  DataPath feature_euler_angles_array_path;
  DataPath feature_phases_array_path;
  DataPath crystal_structures_array_path;
  DataPath face_ensemble_attribute_matrix_name;
  DataPath gbcd_array_name;
};

/**
 * @class ComputeGBCD
 * @brief Computes a five-dimensional grain boundary distribution.
 *
 * Triangle areas accumulate by misorientation and boundary-normal bins. The
 * final histogram uses multiples of random distribution. Feature and ensemble
 * data stays local. Triangle data uses 50,000-face chunks so the worker uses
 * local raw buffers instead of OOC element access.
 */
class ORIENTATIONANALYSIS_EXPORT ComputeGBCD
{
public:
  /**
   * @brief Initializes GBCD computation.
   * @param dataStructure Provides selected arrays.
   * @param mesgHandler Supplies progress messages.
   * @param shouldCancel Signals cancellation.
   * @param inputValues Identifies selected arrays and GBCD resolution.
   * @pre dataStructure, mesgHandler, shouldCancel, and inputValues outlive this
   *      executor.
   */
  ComputeGBCD(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeGBCDInputValues* inputValues);
  /**
   * @brief Destroys the GBCD executor.
   */
  ~ComputeGBCD() noexcept = default;

  ComputeGBCD(const ComputeGBCD&) = delete;
  ComputeGBCD(ComputeGBCD&&) noexcept = delete;
  ComputeGBCD& operator=(const ComputeGBCD&) = delete;
  ComputeGBCD& operator=(ComputeGBCD&&) noexcept = delete;

  /**
   * @brief Computes the GBCD histogram.
   * @return Success, or an error for an invalid participating Phase or Laue index or bulk I/O.
   *
   * Cancellation returns success with completed chunks preserved.
   */
  Result<> operator()();

  /**
   * @brief Returns the retained cancellation flag.
   * @return Reference to the cancellation flag supplied at construction.
   */
  const std::atomic_bool& getCancel();

private:
  DataStructure& m_DataStructure;
  const ComputeGBCDInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
