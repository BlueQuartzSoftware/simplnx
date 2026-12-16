#pragma once

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/simplnx_export.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace nx::core::color_table_utilities
{

/**
 * @brief This holds a ColorPreset object that can be read/written to JSON
 */
struct SIMPLNX_EXPORT ColorPreset
{
  std::string name;
  std::string color_space;
  std::string source;
  std::string license;
  std::string creator;

  std::vector<float32> nan_color;
  std::vector<float32> rgb_points;
  std::vector<float32> indexed_colors;

  nlohmann::json annotations;
  bool default_map = false;

  bool invalid = true;

  explicit ColorPreset(const nlohmann::json& a);
  ColorPreset();

  nlohmann::json toJson() const;

  std::string toJsonString(int indent = -1) const;
};

using ColorPresetsVectorType = std::vector<ColorPreset>;

/**
 * @brief Converts the default JSON color table data into the internal representation as
 * a `ColorPreset`
 * @param rgbPreset Load RGB Presets
 * @param indexedPreset Load Indexed Color Preset
 * @return
 */
SIMPLNX_EXPORT Result<ColorPresetsVectorType> CacheAllPresets(bool rgbPreset, bool indexedPreset);

/**
 * @brief LoadRGBPresets This method will combine RGB json presets from the ColorTable.hpp JSON string
 * @return The json object result
 */
SIMPLNX_EXPORT Result<nlohmann::json> LoadAllRGBPresets();

/**
 * @brief This method will combine Indexed Color json presets from the ColorTable.hpp JSON string
 * @return
 */
SIMPLNX_EXPORT Result<nlohmann::json> LoadAllIndexedPresets();

/**
 * @brief Load all color preset objects into a JSON representation
 * @return
 */
SIMPLNX_EXPORT Result<nlohmann::json> LoadAllPresets();

/**
 * @brief ExtractControlPoints This method will create a 2-D array of control points based on the name of the preset
 * @param presetName this is a string that corresponds to a "name" of a json object
 * @return a result object holding errors and a vector<float64> that can be empty.
 */
SIMPLNX_EXPORT Result<std::vector<float32>> ExtractControlPoints(const std::string& presetName);

/**
 * @brief GetDefaultRGBPresetName This method will look for RGB json presets from the ColorTable.hpp JSON and return the first 'name' string
 * @return The string name of the first RGB preset or empty string if none found
 */
SIMPLNX_EXPORT std::string GetDefaultRGBPresetName();

/**
 * @brief IsValidPreset Returns true if the preset has the "RGBPoints" and "ColorSpace" keys
 * @param preset The preset to check in JSON form
 * @return
 */
SIMPLNX_EXPORT bool IsValidPreset(const nlohmann::json& preset);

/**
 * @brief IsValidPreset Returns true if the preset has the "RGBPoints" and "ColorSpace" keys
 * @param preset The preset to check as a ColorPreset object
 * @return
 */
SIMPLNX_EXPORT bool IsValidPreset(const ColorPreset& preset);

/**
 * @brief IsValidPreset Returns true if the preset has the "IndexedColors" keys
 * @param preset The preset to check in JSON form
 * @return
 */
SIMPLNX_EXPORT bool IsValidIndexedPreset(const nlohmann::json& preset);

/**
 * @brief IsValidPreset Returns true if the preset has the "IndexedColors" keys
 * @param preset The preset to check as a ColorPreset object
 * @return
 */
SIMPLNX_EXPORT bool IsValidIndexedPreset(const ColorPreset& preset);

/**
 * @class FiniteScalarRange
 * @brief Accumulates finite extrema in the source type.
 * @tparam T Numeric scalar type.
 */
template <typename T>
class FiniteScalarRange
{
public:
  /**
   * @brief Adds one sample to the scalar range.
   * @param value Sample to include if finite.
   */
  void add(T value)
  {
    if constexpr(std::is_floating_point_v<T>)
    {
      if(!std::isfinite(value))
      {
        return;
      }
    }
    m_Minimum = std::min(m_Minimum, value);
    m_Maximum = std::max(m_Maximum, value);
  }

  /**
   * @brief Returns the finite minimum and maximum.
   * @return Zero for both bounds when there are no finite samples.
   */
  std::pair<T, T> values() const
  {
    return m_Minimum <= m_Maximum ? std::pair{m_Minimum, m_Maximum} : std::pair<T, T>{};
  }

private:
  T m_Minimum = std::numeric_limits<T>::max();
  T m_Maximum = std::numeric_limits<T>::lowest();
};

/**
 * @brief Normalizes a sample using the finite native range.
 * @tparam T Numeric scalar type.
 * @param value Sample to normalize.
 * @param arrayMin Finite minimum.
 * @param arrayMax Finite maximum.
 * @return Coordinate in [0, 1]. A constant range or nonfinite sample maps to zero.
 */
template <typename T>
inline float64 NormalizeValue(T value, T arrayMin, T arrayMax)
{
  if constexpr(std::is_floating_point_v<T>)
  {
    if(!std::isfinite(value))
    {
      return 0.0;
    }
  }
  if(arrayMin == arrayMax || value <= arrayMin)
  {
    return 0.0;
  }
  if(value >= arrayMax)
  {
    return 1.0;
  }

  float64 fraction = 0.0;
  if constexpr(std::is_integral_v<T> && !std::is_same_v<T, bool>)
  {
    // The ordered distances fit the corresponding unsigned type, even across zero.
    using UnsignedType = std::make_unsigned_t<T>;
    const auto numerator = static_cast<UnsignedType>(static_cast<UnsignedType>(value) - static_cast<UnsignedType>(arrayMin));
    const auto denominator = static_cast<UnsignedType>(static_cast<UnsignedType>(arrayMax) - static_cast<UnsignedType>(arrayMin));
    fraction = static_cast<float64>(numerator) / static_cast<float64>(denominator);
  }
  else
  {
    const float64 low = static_cast<float64>(arrayMin);
    const float64 high = static_cast<float64>(arrayMax);
    const float64 current = static_cast<float64>(value);
    // Halve the operands before subtracting when the full width can overflow.
    if(low < 0 && high > 0 && high >= std::numeric_limits<float64>::max() + low)
    {
      fraction = (current * 0.5 - low * 0.5) / (high * 0.5 - low * 0.5);
    }
    else
    {
      fraction = (current - low) / (high - low);
    }
  }
  // A rounded interior fraction must not select the exact upper endpoint.
  return std::clamp(fraction, 0.0, std::nextafter(1.0, 0.0));
}

/**
 * @brief Builds the normalized bin-point (A-value) vector from a flattened [A,R,G,B] control-point array.
 */
SIMPLNX_EXPORT std::vector<float64> NormalizeBinPoints(const std::vector<float32>& controlPoints);

/**
 * @brief Samples RGB channels using Float64 interpolation and truncates them to bytes.
 * @pre Control points and bins are finite and ordered, and numControlColors matches their sizes.
 * @param normalizedValue Coordinate in [0, 1]. The endpoints select the first and last color.
 * @param binPoints Normalized control positions.
 * @param controlPoints Packed position and RGB values.
 * @param numControlColors Number of control colors.
 * @return Red, green, and blue bytes.
 */
SIMPLNX_EXPORT std::array<uint8, 3> ComputeRgbFromControlPoints(float64 normalizedValue, const std::vector<float64>& binPoints, const std::vector<float32>& controlPoints, usize numControlColors);

} // namespace nx::core::color_table_utilities
