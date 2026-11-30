#pragma once

#include "NXImageProcessing/NXImageProcessing_export.hpp"

#include "simplnx/Filter/FilterTraits.hpp"
#include "simplnx/Filter/IFilter.hpp"

namespace nx::core
{
/**
 * @class ThresholdMaximumConnectedComponentsImageFilter
 * @brief Chooses a lower intensity threshold by comparing face-connected component counts.
 * @details The bounded search tests two candidate bands and favors the left candidate on a tie.
 * It stops when the native interval spans at most two input-intensity units or when rounding prevents further progress.
 * Scalar numeric input produces a UInt8 image. Nonfinite input values receive the selected Outside Value.
 */
class NXIMAGEPROCESSING_EXPORT ThresholdMaximumConnectedComponentsImageFilter : public IFilter
{
public:
  ThresholdMaximumConnectedComponentsImageFilter() = default;
  ~ThresholdMaximumConnectedComponentsImageFilter() noexcept override = default;

  ThresholdMaximumConnectedComponentsImageFilter(const ThresholdMaximumConnectedComponentsImageFilter&) = delete;
  ThresholdMaximumConnectedComponentsImageFilter(ThresholdMaximumConnectedComponentsImageFilter&&) noexcept = delete;
  ThresholdMaximumConnectedComponentsImageFilter& operator=(const ThresholdMaximumConnectedComponentsImageFilter&) = delete;
  ThresholdMaximumConnectedComponentsImageFilter& operator=(ThresholdMaximumConnectedComponentsImageFilter&&) noexcept = delete;

  // Parameter Keys (reuse the legacy ITK filter's key strings so a shared param-setter drives both).
  static constexpr StringLiteralType k_InputImageGeomPath_Key = "input_image_geometry_path";
  static constexpr StringLiteralType k_InputImageDataPath_Key = "input_image_data_path";
  static constexpr StringLiteralType k_OutputImageArrayName_Key = "output_array_name";
  static constexpr StringLiteralType k_MinimumObjectSizeInPixels_Key = "minimum_object_size_in_pixels";
  static constexpr StringLiteralType k_UpperBoundaryMode_Key = "upper_boundary_mode_index";
  static constexpr StringLiteralType k_UpperBoundary_Key = "upper_boundary";
  static constexpr StringLiteralType k_InsideValue_Key = "inside_value";
  static constexpr StringLiteralType k_OutsideValue_Key = "outside_value";

  std::string name() const override;
  std::string className() const override;
  Uuid uuid() const override;
  std::string humanName() const override;
  std::vector<std::string> defaultTags() const override;
  Parameters parameters() const override;
  VersionType parametersVersion() const override;
  /** @brief Saves a finite Upper Boundary, preserving a finite inactive cutoff for later use. */
  nlohmann::json toJson(const Arguments& args) const override;
  /** @brief Migrates saved numeric cutoffs and the signed infinity tokens formerly used for Upper Boundary. */
  Result<Arguments> fromJson(const nlohmann::json& json) const override;
  UniquePointerType clone() const override;

protected:
  PreflightResult preflightImpl(const DataStructure& dataStructure, const Arguments& filterArgs, const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                                const ExecutionContext& executionContext) const override;
  Result<> executeImpl(DataStructure& dataStructure, const Arguments& filterArgs, const PipelineFilter* pipelineNode, const MessageHandler& messageHandler, const std::atomic_bool& shouldCancel,
                       const ExecutionContext& executionContext) const override;

private:
  Result<Arguments> readSavedArguments(const nlohmann::json& json) const;
};
} // namespace nx::core

SIMPLNX_DEF_FILTER_TRAITS(nx::core, ThresholdMaximumConnectedComponentsImageFilter, "1d103fda-8d59-49a6-b586-316ec06bf581");
