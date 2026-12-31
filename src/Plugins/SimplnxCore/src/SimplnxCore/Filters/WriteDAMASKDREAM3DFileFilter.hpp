#pragma once

#include "SimplnxCore/SimplnxCore_export.hpp"

#include "simplnx/Filter/FilterTraits.hpp"
#include "simplnx/Filter/IFilter.hpp"

namespace nx::core
{
/**
 * @class WriteDAMASKDREAM3DFileFilter
 * @brief Writes a minimal DREAM3D file for DAMASK's DREAM3D importer.
 */
class SIMPLNXCORE_EXPORT WriteDAMASKDREAM3DFileFilter : public IFilter
{
public:
  WriteDAMASKDREAM3DFileFilter() = default;
  ~WriteDAMASKDREAM3DFileFilter() noexcept override = default;

  WriteDAMASKDREAM3DFileFilter(const WriteDAMASKDREAM3DFileFilter&) = delete;
  WriteDAMASKDREAM3DFileFilter(WriteDAMASKDREAM3DFileFilter&&) noexcept = delete;
  WriteDAMASKDREAM3DFileFilter& operator=(const WriteDAMASKDREAM3DFileFilter&) = delete;
  WriteDAMASKDREAM3DFileFilter& operator=(WriteDAMASKDREAM3DFileFilter&&) noexcept = delete;

  static constexpr StringLiteralType k_OutputFile_Key = "output_file";
  static constexpr StringLiteralType k_UseCompression_Key = "use_compression";
  static constexpr StringLiteralType k_CompressionLevel_Key = "compression_level";
  static constexpr StringLiteralType k_Representation_Key = "representation_index";
  static constexpr StringLiteralType k_WritePhaseNames_Key = "write_phase_names";
  static constexpr StringLiteralType k_ScaleToMeters_Key = "scale_to_meters";
  static constexpr StringLiteralType k_ImageGeometryPath_Key = "image_geometry_path";
  static constexpr StringLiteralType k_CellEulerAnglesArrayPath_Key = "cell_euler_angles_array_path";
  static constexpr StringLiteralType k_CellPhasesArrayPath_Key = "cell_phases_array_path";
  static constexpr StringLiteralType k_FeatureIdsArrayPath_Key = "feature_ids_array_path";
  static constexpr StringLiteralType k_FeatureEulerAnglesArrayPath_Key = "feature_euler_angles_array_path";
  static constexpr StringLiteralType k_FeaturePhasesArrayPath_Key = "feature_phases_array_path";
  static constexpr StringLiteralType k_PhaseNamesArrayPath_Key = "phase_names_array_path";

  /// Returns the filter name.
  std::string name() const override;
  /// Returns the C++ class name.
  std::string className() const override;
  /// Returns the filter UUID.
  Uuid uuid() const override;
  /// Returns the display name.
  std::string humanName() const override;
  /// Returns the default search tags.
  std::vector<std::string> defaultTags() const override;
  /// Returns the export parameters.
  Parameters parameters() const override;
  /// Returns the parameter version.
  VersionType parametersVersion() const override;
  /// Creates another instance of this filter.
  UniquePointerType clone() const override;

protected:
  /**
   * @brief Validates the selected representation and export inputs.
   * @param dataStructure Contains the selected geometry and arrays.
   * @param filterArgs Contains the parameter values.
   * @param messageHandler Receives preflight messages.
   * @param shouldCancel Indicates that preflight must stop.
   * @param executionContext Resolves relative paths.
   * @return Output actions and preflight values, or validation errors.
   */
  PreflightResult preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                                const ExecutionContext& executionContext) const override;

  /**
   * @brief Writes the selected data to a DREAM3D file with the fixed names DAMASK expects.
   * @param dataStructure Contains the selected geometry and arrays.
   * @param filterArgs Contains the parameter values.
   * @param pipelineNode Identifies the executing pipeline node.
   * @param messageHandler Receives progress messages.
   * @param shouldCancel Indicates that execution must stop.
   * @param executionContext Resolves relative paths.
   * @return Success, cancellation, or an export error.
   */
  Result<> executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* pipelineNode, const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                       const ExecutionContext& executionContext) const override;
};
} // namespace nx::core

SIMPLNX_DEF_FILTER_TRAITS(nx::core, WriteDAMASKDREAM3DFileFilter, "af751ada-0e38-405f-8109-a28d5da5b786");
