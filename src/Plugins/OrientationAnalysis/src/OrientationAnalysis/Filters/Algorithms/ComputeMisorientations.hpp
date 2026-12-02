#pragma once

#include "OrientationAnalysis/OrientationAnalysis_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/AlignSections.hpp"

#include <vector>

namespace nx::core
{

namespace compute_misorientations_constants
{

const ChoicesParameter::ChoicesType k_ComputationTypeStrings = {"Use Arrays", "Use Reference Axis Angle"};
constexpr ChoicesParameter::ValueType k_UseArraysIndex = 0;
constexpr ChoicesParameter::ValueType k_UseReferenceAxesIndex = 1;

} // namespace compute_misorientations_constants

/**
 * @struct ComputeMisorientationsInputValues
 * @brief Identifies misorientation inputs and settings.
 *
 * ReferenceOrientation stores an axis and an angle in degrees when
 * ComputationType selects the reference mode.
 */
struct ORIENTATIONANALYSIS_EXPORT ComputeMisorientationsInputValues
{
  DataPath input_orientation_path1;
  DataPath input_orientation_path2;
  VectorFloat32ParameterType::ValueType reference_orientation;
  ChoicesParameter::ValueType computation_type{};
  DataPath input_phases_array_path;
  DataPath output_misorientations_path;
  DataPath input_crystal_structures_array_path;
};

/**
 * @class ComputeMisorientations
 * @brief Computes one axis-angle misorientation for each input tuple.
 *
 * Cell arrays use bounded bulk buffers. Crystal structures remain local for
 * repeated phase lookup.
 */
class ORIENTATIONANALYSIS_EXPORT ComputeMisorientations
{
public:
  /**
   * @brief Initializes misorientation computation.
   * @param dataStructure Provides selected arrays.
   * @param messageHandler Supplies the filter message handler.
   * @param shouldCancel Signals cancellation.
   * @param inputValues Identifies selected arrays and computation mode.
   * @pre dataStructure, messageHandler, shouldCancel, and inputValues outlive
   *      this executor.
   */
  ComputeMisorientations(DataStructure& dataStructure, const IFilter::MessageHandler& messageHandler, const std::atomic_bool& shouldCancel, ComputeMisorientationsInputValues* inputValues);
  /**
   * @brief Destroys the misorientation executor.
   */
  ~ComputeMisorientations() noexcept = default;

  ComputeMisorientations(const ComputeMisorientations&) = delete;
  ComputeMisorientations(ComputeMisorientations&&) noexcept = delete;
  ComputeMisorientations& operator=(const ComputeMisorientations&) = delete;
  ComputeMisorientations& operator=(ComputeMisorientations&&) noexcept = delete;

  /**
   * @brief Checks the axis of the Reference Axis-Angle. preflightImpl() calls it.
   * @param inputValues Supplies ComputationType and ReferenceOrientation. The axis is checked only when ComputationType
   * selects the reference mode.
   * @return k_InvalidReferenceAxisError when an axis component is NaN or infinite or the axis is [0, 0, 0].
   */
  static Result<> ValidateReferenceAxis(const ComputeMisorientationsInputValues& inputValues);

  /// Error code for a Reference Axis-Angle axis that is not finite or has length 0.
  static constexpr int32 k_InvalidReferenceAxisError = -68005;

  /**
   * @brief Computes misorientations.
   * @return Success, or an error for invalid Phase or Laue indices, or bulk I/O.
   * @pre ValidateReferenceAxis() accepted the Reference Axis-Angle.
   *
   * Cancellation returns success with completed chunks preserved.
   */
  Result<> operator()();

private:
  DataStructure& m_DataStructure;
  const ComputeMisorientationsInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};
} // namespace nx::core
