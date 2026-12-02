#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

namespace nx::core
{

/**
 * @struct ComputeGBCDPoleFigureInputValues
 * @brief Holds GBCD pole-figure input values.
 *
 * A GBCD is a five-dimensional grain-boundary distribution. These values select one phase,
 * misorientation, and square output image.
 *
 * PhaseOfInterest is one-based. MisorientationRotation stores an angle in degrees followed by an
 * axis. The executors reject an axis that is not finite or has length 0, and normalize the axis. OutputImageDimension specifies the square side length
 * in pixels.
 */
struct ORIENTATIONANALYSIS_EXPORT ComputeGBCDPoleFigureInputValues
{
  int32 phase_of_interest{};
  VectorFloat32ParameterType::ValueType misorientation_rotation;
  DataPath gbcd_array_path;
  DataPath crystal_structures_array_path;
  int32 output_image_dimension{};
  DataPath image_geometry_path;
  std::string cell_attribute_matrix_name;
  std::string cell_intensity_array_name;
};

/**
 * @class ComputeGBCDPoleFigureDirect
 * @brief Generates a pole figure from a full in-memory GBCD cache.
 *
 * The dispatcher normally selects this class for the in-memory scenario. It
 * copies the full GBCD and crystal-structure arrays into local caches. It
 * allocates a zero-filled full output buffer before parallel pixel calculation,
 * then writes that buffer after the calculation. Workers access only local
 * caches and disjoint output pixels.
 * This design gives no generic DataArray or DataStore concurrency guarantee.
 * The full cache is unsuitable when OOC data has many phases.
 *
 * The executor retains the cancellation flag for getCancel(). operator() does
 * not inspect the flag, so the current computation runs to completion.
 *
 * @see ComputeGBCDPoleFigureScanline for the OOC-optimized variant.
 */
class ORIENTATIONANALYSIS_EXPORT ComputeGBCDPoleFigureDirect
{
public:
  /**
   * @brief Initializes the direct GBCD pole-figure executor.
   * @param dataStructure Provides the selected arrays.
   * @param mesgHandler Supplies the filter message handler.
   * @param shouldCancel Provides the retained cancellation flag.
   * @param inputValues Identifies pole-figure settings.
   * @pre dataStructure, mesgHandler, shouldCancel, and inputValues outlive this
   *      executor.
   */
  ComputeGBCDPoleFigureDirect(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ComputeGBCDPoleFigureInputValues* inputValues);

  /**
   * @brief Destroys the direct GBCD pole-figure executor.
   */
  ~ComputeGBCDPoleFigureDirect() noexcept = default;

  ComputeGBCDPoleFigureDirect(const ComputeGBCDPoleFigureDirect&) = delete;
  ComputeGBCDPoleFigureDirect(ComputeGBCDPoleFigureDirect&&) noexcept = delete;
  ComputeGBCDPoleFigureDirect& operator=(const ComputeGBCDPoleFigureDirect&) = delete;
  ComputeGBCDPoleFigureDirect& operator=(ComputeGBCDPoleFigureDirect&&) noexcept = delete;

  /**
   * @brief Checks the axis of the Misorientation Angle-Axis. preflightImpl() and both executors call it.
   * @param misorientationRotation Angle in degrees followed by the h, k and l axis components.
   * @return k_InvalidMisorientationAxisError when an axis component is NaN or infinite or the axis is [0, 0, 0].
   */
  static Result<> ValidateMisorientationAxis(const std::vector<float32>& misorientationRotation);

  /// Error code for a Misorientation Angle-Axis axis that is not finite or has length 0.
  static constexpr int32 k_InvalidMisorientationAxisError = -34646;

  /**
   * @brief Generates the pole figure.
   * @return An error for an invalid Phase or Laue index, or bulk I/O.
   * @pre ValidateMisorientationAxis() accepted the Misorientation Axis-Angle.
   *
   * The executor does not inspect cancellation and runs the current computation
   * to completion.
   */
  Result<> operator()();

  /**
   * @brief Returns the retained cancellation flag.
   * @return Reference to the cancellation flag supplied at construction.
   *
   * operator() does not inspect this flag.
   */
  const std::atomic_bool& getCancel();

private:
  DataStructure& m_DataStructure;
  const ComputeGBCDPoleFigureInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

} // namespace nx::core
