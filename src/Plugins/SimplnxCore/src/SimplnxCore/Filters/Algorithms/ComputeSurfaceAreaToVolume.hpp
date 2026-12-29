#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Common/Constants.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"

#include <cmath>

namespace nx::core
{

/**
 * @struct ComputeSurfaceAreaToVolumeInputValues
 * @brief Stores validated paths and the optional sphericity selection.
 */
struct SIMPLNXCORE_EXPORT ComputeSurfaceAreaToVolumeInputValues
{
  DataPath feature_ids_array_path;
  DataPath num_cells_array_path;
  DataPath surface_area_volume_ratio_array_name;
  bool calculate_sphericity{};
  DataPath sphericity_array_name;
  DataPath input_image_geometry;
};

/**
 * @brief Computes the circularity of a feature in a 2D image: 2 * sqrt(pi * area) / perimeter.
 *
 * This is the circumference of the circle of equal area divided by the perimeter, so a circle has circularity 1.
 * The result is not finite when the perimeter is zero or the area is negative.
 * @param area Feature area.
 * @param perimeter Counted boundary length of the feature.
 * @return Dimensionless circularity.
 */
inline float64 ComputeCircularity(float64 area, float64 perimeter)
{
  return 2.0 * std::sqrt(constants::k_PiD * area) / perimeter;
}

/**
 * @class ComputeSurfaceAreaToVolume
 * @brief Dispatches surface metrics by Feature Id storage.
 *
 * The cell-scale Feature Id array drives dispatch because six-neighbor reads can
 * thrash disk chunks. Feature-level arrays do not affect selection.
 *
 * @see ComputeSurfaceAreaToVolumeDirect, ComputeSurfaceAreaToVolumeScanline, DispatchAlgorithm
 */
class SIMPLNXCORE_EXPORT ComputeSurfaceAreaToVolume
{
public:
  /**
   * @brief Creates a surface-metric dispatcher.
   * @param dataStructure Provides the selected arrays and geometry.
   * @param mesgHandler Receives progress messages.
   * @param shouldCancel Stops later slices when true.
   * @param inputValues Specifies validated paths and options. The caller must
   * keep this object alive for the dispatcher lifetime.
   */
  ComputeSurfaceAreaToVolume(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeSurfaceAreaToVolumeInputValues* inputValues);
  /**
   * @brief Destroys the non-owning dispatcher.
   */
  ~ComputeSurfaceAreaToVolume() noexcept = default;

  ComputeSurfaceAreaToVolume(const ComputeSurfaceAreaToVolume&) = delete;
  ComputeSurfaceAreaToVolume(ComputeSurfaceAreaToVolume&&) noexcept = delete;
  ComputeSurfaceAreaToVolume& operator=(const ComputeSurfaceAreaToVolume&) = delete;
  ComputeSurfaceAreaToVolume& operator=(ComputeSurfaceAreaToVolume&&) noexcept = delete;

  /**
   * @brief Dispatches the surface-metric calculation.
   * @return Error from the selected implementation.
   */
  Result<> operator()();

  const std::atomic_bool& getCancel();

private:
  DataStructure& m_DataStructure;
  const ComputeSurfaceAreaToVolumeInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
