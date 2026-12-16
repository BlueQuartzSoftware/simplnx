#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"

#include <fmt/format.h>

#include <string>

namespace nx::core
{
inline constexpr StringLiteralType k_MDFArrayName = "MDF";
inline constexpr StringLiteralType k_AngleDistributionAMName = "Angle Distribution";
inline constexpr StringLiteralType k_AnglesArrayName = "Angles";
inline constexpr StringLiteralType k_MDFDensityArrayName = "MDF Density";
inline constexpr StringLiteralType k_RandomDensityArrayName = "Random Density";

inline std::string PhaseGroupName(int32 p)
{
  return fmt::format("Phase-{}", p);
}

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
  ComputeMDF(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeMDFInputValues* inputValues);
  ~ComputeMDF() noexcept = default;

  ComputeMDF(const ComputeMDF&) = delete;
  ComputeMDF(ComputeMDF&&) noexcept = delete;
  ComputeMDF& operator=(const ComputeMDF&) = delete;
  ComputeMDF& operator=(ComputeMDF&&) noexcept = delete;

  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeMDFInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
