#include "ColorTableUtilities.hpp"

#include "simplnx/Utilities/StringUtilities.hpp"
#include "simplnx/util/ColorTable.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>

using namespace nx::core;

namespace
{
constexpr nx::core::usize k_ControlPointCompSize = 4;
} // namespace

/* *****************************************************************************
 *
 * ColorTableUtilities::ColorPreset Implementation
 *
 ******************************************************************************/

color_table_utilities::ColorPreset::ColorPreset() = default;

color_table_utilities::ColorPreset::ColorPreset(const nlohmann::json& a)
{
  if(a.contains("Name") && a["Name"].is_string())
  {
    this->name = a["Name"].get<std::string>();
  }
  if(a.contains("ColorSpace") && a["ColorSpace"].is_string())
  {
    this->color_space = a["ColorSpace"].get<std::string>();
  }
  if(a.contains("Source") && a["Source"].is_string())
  {
    this->source = a["Source"].get<std::string>();
  }
  if(a.contains("License") && a["License"].is_string())
  {
    this->license = a["License"].get<std::string>();
  }
  if(a.contains("Creator") && a["Creator"].is_string())
  {
    this->creator = a["Creator"].get<std::string>();
  }

  if(a.contains("NanColor") && a["NanColor"].is_array())
  {
    this->nan_color = a["NanColor"].get<std::vector<float>>();
  }
  if(a.contains("RGBPoints") && a["RGBPoints"].is_array())
  {
    this->rgb_points = a["RGBPoints"].get<std::vector<float>>();
  }
  if(a.contains("IndexedColors") && a["IndexedColors"].is_array())
  {
    this->indexed_colors = a["IndexedColors"].get<std::vector<float>>();
  }

  if(a.contains("DefaultMap") && a["DefaultMap"].is_boolean())
  {
    this->default_map = a["DefaultMap"].get<bool>();
  }

  if(a.contains("Annotations"))
  {
    this->annotations = a["Annotations"].get<nlohmann::json>();
  }
  this->invalid = false;
}

nlohmann::json color_table_utilities::ColorPreset::toJson() const
{
  nlohmann::json json;
  json["Name"] = name;
  json["ColorSpace"] = color_space;
  json["Source"] = source;
  json["License"] = license;
  json["Creator"] = creator;
  json["NanColor"] = nan_color;
  json["RGBPoints"] = rgb_points;
  json["IndexedColors"] = indexed_colors;
  json["DefaultMap"] = default_map;
  json["Annotations"] = annotations;
  return json;
}

std::string color_table_utilities::ColorPreset::toJsonString(int indent) const
{
  nlohmann::json json = toJson();
  return json.dump(indent);
}

/* *****************************************************************************
 *
 * Begin ColorTableUtilities Functions
 *
 ******************************************************************************/

bool color_table_utilities::IsValidPreset(const ColorPreset& preset)
{
  return !preset.rgb_points.empty() && ((preset.color_space == "RGB" || preset.color_space == "Diverging" || preset.color_space == "Lab" || preset.color_space == "CIELAB"));
}

bool color_table_utilities::IsValidIndexedPreset(const ColorPreset& preset)
{
  return !preset.indexed_colors.empty();
}

bool color_table_utilities::IsValidPreset(const nlohmann::json& preset)
{
  const bool hasRgbPoints = preset.contains("RGBPoints");
  const bool rgbPointsIsArray = (hasRgbPoints && preset["RGBPoints"].is_array());
  const bool hasColorSpace = preset.contains("ColorSpace");
  const std::string colorSpaceValue = (hasColorSpace ? preset["ColorSpace"].get<std::string>() : "");

  return rgbPointsIsArray && (hasColorSpace && (colorSpaceValue == "RGB" || colorSpaceValue == "Diverging" || colorSpaceValue == "Lab" || colorSpaceValue == "CIELAB"));
}

bool color_table_utilities::IsValidIndexedPreset(const nlohmann::json& preset)
{
  const bool hasIndexedColors = preset.contains("IndexedColors");
  const bool indexedColorsIsArray = hasIndexedColors && preset["IndexedColors"].is_array();
  return indexedColorsIsArray;
}

Result<nlohmann::json> color_table_utilities::LoadAllRGBPresets()
{
  nlohmann::json rgbPresets;

  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if(IsValidPreset(preset))
    {
      rgbPresets.push_back(preset);
    }
  }

  // Sort the presets by name
  // NOLINTNEXTLINE(modernize-use-ranges) nlohmann::json iterators do not satisfy the std::ranges iterator concepts.
  std::sort(rgbPresets.begin(), rgbPresets.end(),
            [](const nlohmann::json& a, const nlohmann::json& b) { return string_utilities::ToLower(a["Name"].get<std::string>()) < string_utilities::ToLower(b["Name"].get<std::string>()); });

  return {rgbPresets};
}

Result<nlohmann::json> color_table_utilities::LoadAllIndexedPresets()
{
  nlohmann::json indexedPresets;

  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if(IsValidIndexedPreset(preset))
    {
      indexedPresets.push_back(preset);
    }
  }

  // Sort the presets by name
  // NOLINTNEXTLINE(modernize-use-ranges) nlohmann::json iterators do not satisfy the std::ranges iterator concepts.
  std::sort(indexedPresets.begin(), indexedPresets.end(),
            [](const nlohmann::json& a, const nlohmann::json& b) { return string_utilities::ToLower(a["Name"].get<std::string>()) < string_utilities::ToLower(b["Name"].get<std::string>()); });

  return {indexedPresets};
}

Result<color_table_utilities::ColorPresetsVectorType> color_table_utilities::CacheAllPresets(bool rgbPreset, bool indexedPreset)
{
  ColorPresetsVectorType presets;
  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if((indexedPreset && IsValidIndexedPreset(preset)) || (rgbPreset && IsValidPreset(preset)))
    {
      presets.emplace_back(preset);
    }
  }

  // Sort the presets by name
  std::ranges::sort(presets, [](const ColorPreset& a, const ColorPreset& b) { return string_utilities::ToLower(a.name) < string_utilities::ToLower(b.name); });

  return {presets};
}

Result<nlohmann::json> color_table_utilities::LoadAllPresets()
{
  nlohmann::json presets;

  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if(IsValidIndexedPreset(preset) || IsValidPreset(preset))
    {
      presets.push_back(preset);
    }
  }

  // Sort the presets by name
  // NOLINTNEXTLINE(modernize-use-ranges) nlohmann::json iterators do not satisfy the std::ranges iterator concepts.
  std::sort(presets.begin(), presets.end(),
            [](const nlohmann::json& a, const nlohmann::json& b) { return string_utilities::ToLower(a["Name"].get<std::string>()) < string_utilities::ToLower(b["Name"].get<std::string>()); });

  return {presets};
}

Result<std::vector<float32>> color_table_utilities::ExtractControlPoints(const std::string& presetName)
{
  if(presetName.empty())
  {
    return MakeErrorResult<std::vector<float32>>(-36781, "ColorTableUtilities::ExtractControlPoints: Search argument is empty!");
  }

  bool found = false;
  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if(preset.contains("Name") && preset["Name"] == presetName)
    {
      found = true;
      if(preset.contains("RGBPoints"))
      {
        // Migrate colorControlPoints values from JsonArray to array.
        return {{preset["RGBPoints"].get<std::vector<float32>>()}};
      }
    }
  }

  if(!found)
  {
    return MakeErrorResult<std::vector<float32>>(-36782, fmt::format("Unknown color preset '{}'.", presetName));
  }

  return MakeErrorResult<std::vector<float32>>(-36783, fmt::format("Color preset '{}' does not define 'RGBPoints'.", presetName));
}

std::string color_table_utilities::GetDefaultRGBPresetName()
{
  for(const auto& preset : ColorTable::k_DefaultColorTableJson)
  {
    if(preset.contains("ColorSpace") && preset["ColorSpace"] == "RGB")
    {
      return preset["Name"];
    }
  }

  return {};
}

std::vector<float64> color_table_utilities::NormalizeBinPoints(const std::vector<float32>& controlPoints)
{
  const usize numControlColors = controlPoints.size() / k_ControlPointCompSize;
  std::vector<float64> binPoints;
  binPoints.reserve(numControlColors);
  for(usize i = 0; i < numControlColors; i++)
  {
    binPoints.push_back(controlPoints[i * k_ControlPointCompSize]);
  }
  const float64 binMin = binPoints.front();
  const float64 binMax = binPoints.back();
  if(binMax == binMin)
  {
    // Single control color or all-equal A-values: avoid a 0/0 divide and map every bin point to 0.0F.
    std::ranges::fill(binPoints, 0.0);
    return binPoints;
  }
  for(auto& binPoint : binPoints)
  {
    binPoint = (binPoint - binMin) / (binMax - binMin);
  }
  return binPoints;
}

std::array<uint8, 3> color_table_utilities::ComputeRgbFromControlPoints(float64 normalizedValue, const std::vector<float64>& binPoints, const std::vector<float32>& controlPoints,
                                                                        usize numControlColors)
{
  const usize last = numControlColors - 1;
  usize left = 0;
  usize right = 0;
  float64 fraction = 0.0;
  if(normalizedValue >= 1.0)
  {
    left = last;
    right = last;
  }
  else if(normalizedValue > 0.0 && last > 0)
  {
    const auto bound = std::ranges::lower_bound(binPoints, normalizedValue);
    right = std::clamp(static_cast<usize>(bound - binPoints.begin()), usize{1}, last);
    left = right - 1;
    const float64 low = binPoints[left];
    const float64 high = binPoints[right];
    if(high > low)
    {
      fraction = std::clamp((normalizedValue - low) / (high - low), 0.0, 1.0);
    }
  }

  std::array<uint8, 3> rgb{};
  for(usize channel = 0; channel < rgb.size(); ++channel)
  {
    const float64 scaled = (controlPoints[(left * k_ControlPointCompSize) + channel + 1] * (1.0 - fraction) + controlPoints[(right * k_ControlPointCompSize) + channel + 1] * fraction) * 255.0;
    rgb[channel] = static_cast<uint8>(std::clamp(std::isnan(scaled) ? 0.0 : scaled, 0.0, 255.0));
  }
  return rgb;
}
