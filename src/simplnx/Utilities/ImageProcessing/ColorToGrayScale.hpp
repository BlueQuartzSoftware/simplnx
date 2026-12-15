#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/MultiArraySelectionParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"

namespace nx::core
{

/**
 * @struct ConvertColorToGrayScaleInputValues
 * @brief Stores selected color-array paths and grayscale options.
 */
struct SIMPLNX_EXPORT ConvertColorToGrayScaleInputValues
{
  ChoicesParameter::ValueType conversion_algorithm{};
  VectorFloat32ParameterType::ValueType color_weights;
  int32 color_channel{};
  MultiArraySelectionParameter::ValueType input_data_array_paths;
  std::vector<DataPath> output_data_array_paths;
  StringParameter::ValueType output_array_prefix;
};

/**
 * @class ConvertColorToGrayScale
 * @brief Converts selected uint8 color arrays to single-component grayscale arrays.
 *
 * Concrete in-memory stores use parallel raw pointers. Disk-backed arrays use bounded chunk buffers and bulk I/O.
 * The abstract direct fallback accesses DataStore instances in parallel and has no general thread-safety guarantee.
 */
class SIMPLNX_EXPORT ConvertColorToGrayScale
{
public:
  /**
   * @brief Creates a grayscale conversion dispatcher.
   * @param dataStructure Provides the selected arrays.
   * @param mesgHandler Receives progress messages.
   * @param shouldCancel Stops later input arrays when true.
   * @param inputValues Specifies validated paths and options.
   * @pre The input values and all constructor arguments outlive this object.
   */
  ConvertColorToGrayScale(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, ConvertColorToGrayScaleInputValues* inputValues);

  /**
   * @brief Destroys the non-owning grayscale dispatcher.
   */
  ~ConvertColorToGrayScale() noexcept = default;

  ConvertColorToGrayScale(const ConvertColorToGrayScale&) = delete;
  ConvertColorToGrayScale(ConvertColorToGrayScale&&) noexcept = delete;
  ConvertColorToGrayScale& operator=(const ConvertColorToGrayScale&) = delete;
  ConvertColorToGrayScale& operator=(ConvertColorToGrayScale&&) noexcept = delete;

  /**
   * @brief Defines the conversion-mode storage type.
   */
  using EnumType = uint32_t;

  /**
   * @enum ConversionType
   * @brief Specifies grayscale conversion modes.
   */
  enum class ConversionType : EnumType
  {
    Luminosity = 0,   ///< Applies the selected RGB weights.
    Average = 1,      ///< Applies equal RGB weights.
    Lightness = 2,    ///< Averages the minimum and maximum RGB components.
    SingleChannel = 3 ///< Uses the selected RGB component.
  };

  /**
   * @brief Converts selected RGB arrays to grayscale arrays.
   * @return Error for invalid options, unequal path counts, or a conversion failure. Reports clipped values in a warning.
   *
   * The Direct path does not test cancellation within an array. The Scanline path checks before each chunk.
   */
  Result<> operator()();

  const std::atomic_bool& getCancel();

private:
  DataStructure& m_DataStructure;
  const ConvertColorToGrayScaleInputValues* m_InputValues = nullptr;
  const std::atomic_bool& m_ShouldCancel;
  const IFilter::MessageHandler& m_MessageHandler;
};

/**
 * @brief Plans grayscale output arrays without a plugin dependency.
 * @param dataStructure Contains the selected input arrays.
 * @param inputValues Contains conversion settings and output naming settings.
 * @return Output actions or a validation error.
 * RGB modes require at least 3 components. Single-channel mode requires a valid component index.
 */
SIMPLNX_EXPORT IFilter::PreflightResult PreflightColorToGrayScale(const DataStructure& dataStructure, const ConvertColorToGrayScaleInputValues& inputValues);

/**
 * @brief Plans grayscale output after a filter has validated its parameters.
 * @param dataStructure Contains the selected input arrays.
 * @param inputValues Contains conversion settings and output naming settings.
 * @pre Luminosity weights have exactly three finite values, as checked by VectorParameter.
 * @return Output actions or a validation error.
 */
SIMPLNX_EXPORT IFilter::PreflightResult PreflightColorToGrayScaleFromFilter(const DataStructure& dataStructure, const ConvertColorToGrayScaleInputValues& inputValues);

/**
 * @brief Converts selected arrays without a plugin dependency.
 * @param dataStructure Contains the input and output arrays.
 * @param inputValues Contains conversion settings and array paths.
 * @param messageHandler Receives algorithm messages.
 * @param shouldCancel Stops conversion when the value is true.
 * @return An error for invalid options, unequal path counts, or a data-store failure. Reports clipped values in a warning.
 */
SIMPLNX_EXPORT Result<> ConvertColorToGrayScaleArrays(DataStructure& dataStructure, const ConvertColorToGrayScaleInputValues& inputValues, const IFilter::MessageHandler& messageHandler,
                                                      const std::atomic_bool& shouldCancel);

/**
 * @brief Converts arrays and adds the number of clipped values to a caller-owned count.
 * @param dataStructure Contains the input and output arrays.
 * @param inputValues Contains validated conversion settings and array paths.
 * @param messageHandler Receives algorithm messages.
 * @param shouldCancel Stops conversion when true.
 * @param clippedCount Receives the count from completed output, added to its existing value.
 * @return A conversion or data-store error.
 */
SIMPLNX_EXPORT Result<> ConvertColorToGrayScaleArraysWithCount(DataStructure& dataStructure, const ConvertColorToGrayScaleInputValues& inputValues, const IFilter::MessageHandler& messageHandler,
                                                               const std::atomic_bool& shouldCancel, usize& clippedCount);

/**
 * @brief Adds one clipping warning to a conversion result when needed.
 * @param result Receives the warning.
 * @param clippedCount Number of completed output values clipped to UInt8.
 * @param partial True when processing stopped before completion.
 * @return The supplied result and any clipping warning.
 */
SIMPLNX_EXPORT Result<> ReportGrayScaleClipping(Result<> result, usize clippedCount, bool partial);

} // namespace nx::core
