#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"

#include <fmt/format.h>

#include <string>

namespace nx::core
{
/// Output name for the MDF data.
inline constexpr StringLiteralType k_MDFArrayName = "MDF";
/// Output name for the Angle Distribution data.
inline constexpr StringLiteralType k_AngleDistributionAMName = "Angle Distribution";
/// Output name for the Angles data.
inline constexpr StringLiteralType k_AnglesArrayName = "Angles";
/// Output name for the MDF Density data.
inline constexpr StringLiteralType k_MDFDensityArrayName = "MDF Density";
/// Output name for the Random Density data.
inline constexpr StringLiteralType k_RandomDensityArrayName = "Random Density";

/// Returns the output group name for a phase.
inline std::string PhaseGroupName(int32 phaseIndex)
{
  return fmt::format("Phase-{}", phaseIndex);
}

/// Input array paths and density estimation settings.
struct ORIENTATIONANALYSIS_EXPORT ComputeMDFInputValues
{
  DataPath image_geometry_path;
  DataPath cell_euler_angles_array_path;
  DataPath cell_phases_array_path;
  DataPath feature_ids_array_path;
  DataPath crystal_structures_array_path;
  DataPath output_group_path;
  float32 halfwidth_degrees;
  int32 num_curve_points;
  bool use_area_weights;
};

/**
 * @class ComputeMDF
 * @brief Computes the correlated Misorientation Distribution Function (MDF) for each Ensemble/Phase
 * using a de la Vallee Poussin kernel density estimate, as implemented in EbsdLib.
 */
class ORIENTATIONANALYSIS_EXPORT ComputeMDF
{
public:
  /// Constructs the MDF algorithm with the selected inputs.
  ComputeMDF(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, const ComputeMDFInputValues* inputValues);
  ~ComputeMDF() noexcept = default;

  ComputeMDF(const ComputeMDF&) = delete;
  ComputeMDF(ComputeMDF&&) noexcept = delete;
  ComputeMDF& operator=(const ComputeMDF&) = delete;
  ComputeMDF& operator=(ComputeMDF&&) noexcept = delete;

  /// Computes the MDF and angle distributions for each phase.
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeMDFInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
