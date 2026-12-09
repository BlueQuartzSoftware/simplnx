#include "simplnx/Filter/Parameters.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Parameters/BoolParameter.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/Dream3dImportParameter.hpp"
#include "simplnx/Parameters/FileSystemPathParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/Parameters/StringParameter.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/ArrayThreshold.hpp"

#include <catch2/catch.hpp>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>

#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

using namespace nx::core;

namespace
{
constexpr StringLiteralType k_FooParamKey = "FooParam";
constexpr StringLiteralType k_BarParamKey = "BarParam";
constexpr StringLiteralType k_BazParamKey = "BazParam";
constexpr StringLiteralType k_BizParamKey = "BizParam";

template <typename T>
void RequireLegacyFloatRoundTrip(T expected)
{
  const auto result = simpl_conversion::NumberToStringFilterParameterConverter<T>::Convert(nlohmann::json(expected));
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CAPTURE(expected, result.value());

  usize consumed = 0;
  T parsed = 0;
  if constexpr(std::is_same_v<T, float32>)
  {
    parsed = std::stof(result.value(), &consumed);
  }
  else
  {
    parsed = std::stod(result.value(), &consumed);
  }
  CHECK((consumed == result.value().size()));
  CHECK((parsed == expected));
  CHECK((std::signbit(parsed) == std::signbit(expected)));
}

template <typename T>
void RequireLegacyIntegerText(T value, const std::string& expected)
{
  const auto result = simpl_conversion::NumberToStringFilterParameterConverter<T>::Convert(nlohmann::json(value));
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK((result.value() == expected));
}

template <typename T>
void RequireLegacyBinaryBoundaries(int32 lowestExponent)
{
  for(int32 exponent = -20; exponent >= lowestExponent; --exponent)
  {
    CAPTURE(exponent);
    for(const auto sign : std::array<T, 2>{1, -1})
    {
      const auto value = std::ldexp(sign, exponent);
      REQUIRE(std::isnormal(value));
      RequireLegacyFloatRoundTrip(value);
      RequireLegacyFloatRoundTrip(std::nextafter(value, -std::numeric_limits<T>::infinity()));
      RequireLegacyFloatRoundTrip(std::nextafter(value, std::numeric_limits<T>::infinity()));
    }
  }
}
} // namespace

TEST_CASE("simplnx::StringParameter: Legacy numeric conversion preserves precision", "[simplnx][StringParameter][SIMPLConversion]")
{
  SECTION("float32 values round-trip to the original typed value")
  {
    for(const auto value : std::array<float32, 7>{1e-7F, -1e-7F, 1.00000011920928955078125F, 3.5F, -13.25F, 0.0F, -0.0F})
    {
      RequireLegacyFloatRoundTrip(value);
    }
  }

  SECTION("float64 values round-trip to the original typed value")
  {
    for(const auto value : std::array<float64, 7>{1e-7, -1e-7, 1.0000000596046446, 3.5, -13.25, 0.0, -0.0})
    {
      RequireLegacyFloatRoundTrip(value);
    }
  }

  SECTION("integer decimal strings retain all signed and unsigned boundaries")
  {
    RequireLegacyIntegerText<int8>(std::numeric_limits<int8>::lowest(), "-128");
    RequireLegacyIntegerText<int8>(std::numeric_limits<int8>::max(), "127");
    RequireLegacyIntegerText<uint8>(std::numeric_limits<uint8>::lowest(), "0");
    RequireLegacyIntegerText<uint8>(std::numeric_limits<uint8>::max(), "255");
    RequireLegacyIntegerText<int16>(std::numeric_limits<int16>::lowest(), "-32768");
    RequireLegacyIntegerText<int16>(std::numeric_limits<int16>::max(), "32767");
    RequireLegacyIntegerText<uint16>(std::numeric_limits<uint16>::lowest(), "0");
    RequireLegacyIntegerText<uint16>(std::numeric_limits<uint16>::max(), "65535");
    RequireLegacyIntegerText<int32>(std::numeric_limits<int32>::lowest(), "-2147483648");
    RequireLegacyIntegerText<int32>(std::numeric_limits<int32>::max(), "2147483647");
    RequireLegacyIntegerText<uint32>(std::numeric_limits<uint32>::lowest(), "0");
    RequireLegacyIntegerText<uint32>(std::numeric_limits<uint32>::max(), "4294967295");
    RequireLegacyIntegerText<int64>(std::numeric_limits<int64>::lowest(), "-9223372036854775808");
    RequireLegacyIntegerText<int64>(std::numeric_limits<int64>::max(), "9223372036854775807");
    RequireLegacyIntegerText<uint64>(std::numeric_limits<uint64>::lowest(), "0");
    RequireLegacyIntegerText<uint64>(std::numeric_limits<uint64>::max(), "18446744073709551615");
    RequireLegacyIntegerText<int32>(-42, "-42");
    RequireLegacyIntegerText<uint32>(42, "42");
  }

  SECTION("nonnumeric JSON retains the existing error code")
  {
    for(const auto& json : std::array<nlohmann::json, 5>{nlohmann::json("1e-7"), nlohmann::json(true), nlohmann::json(nullptr), nlohmann::json::array(), nlohmann::json::object()})
    {
      CAPTURE(json.dump());
      const auto result = simpl_conversion::DoubleToStringFilterParameterConverterType::Convert(json);
      SIMPLNX_RESULT_REQUIRE_INVALID(result);
      REQUIRE((result.errors().size() == 1));
      CHECK((result.errors().front().code == -1));
    }
  }
}

TEST_CASE("simplnx::StringParameter: Legacy numeric conversion preserves binary boundaries", "[simplnx][StringParameter][SIMPLConversion]")
{
  SECTION("explicit asymmetric float64 rounding intervals")
  {
    RequireLegacyFloatRoundTrip<float64>(0x1p-44);
    RequireLegacyFloatRoundTrip<float64>(0x1p-24);
  }

  SECTION("normal float32 powers and immediate neighbors retain their original values")
  {
    RequireLegacyBinaryBoundaries<float32>(-120);
  }

  SECTION("normal float64 powers and immediate neighbors retain their original values")
  {
    RequireLegacyBinaryBoundaries<float64>(-1000);
  }
}

namespace
{
template <class ParameterT>
concept InsertableAsLinkable = requires(Parameters params, std::unique_ptr<ParameterT> parameter) { params.insertLinkableParameter(std::move(parameter)); };
} // namespace

// insertLinkableParameter() accepts only parameters that implement ILinkableParameter (issue #2055).
static_assert(InsertableAsLinkable<BoolParameter>);
static_assert(InsertableAsLinkable<ChoicesParameter>);
static_assert(!InsertableAsLinkable<StringParameter>);

TEST_CASE("ParametersTest")
{
  Parameters params;
  params.insert(std::make_unique<Int32ParameterType>(k_FooParamKey, "Foo", "Test parameter", 42));
  params.insertSeparator(Parameters::Separator{"Separator Name"});

  REQUIRE_FALSE(params.containsGroup(k_BarParamKey));
  params.insertLinkableParameter(std::make_unique<BoolParameter>(k_BarParamKey, "Bar", "Test parameter", false));
  REQUIRE(params.containsGroup(k_BarParamKey));

  params.insert(std::make_unique<StringParameter>(k_BazParamKey, "Baz", "Test parameter", "default"));

  params.linkParameters(k_BarParamKey, k_BazParamKey, true);

  REQUIRE(params.size() == 3);

  REQUIRE(params.getLayout().size() == 4);

  REQUIRE(std::holds_alternative<Parameters::ParameterKey>(params.getLayout().at(0)));
  REQUIRE(std::holds_alternative<Parameters::Separator>(params.getLayout().at(1)));

  REQUIRE(params.getNumberOfLinkedGroups(k_FooParamKey) == 0);
  REQUIRE(params.getNumberOfLinkedGroups(k_BazParamKey) == 1);

  REQUIRE(params.getLinkedGroups(k_FooParamKey).empty());
  const auto& bazGroups = params.getLinkedGroups(k_BazParamKey);
  REQUIRE(bazGroups.size() == 1);
  REQUIRE(bazGroups.at(0).first == k_BarParamKey);

  const std::vector<std::string> expectedKeys = {k_FooParamKey, k_BarParamKey, k_BazParamKey};

  REQUIRE(params.getKeys() == expectedKeys);

  const std::vector<std::string> expectedGroupKeys = {k_BarParamKey};

  REQUIRE(params.getGroupKeys() == expectedGroupKeys);

  const std::vector<std::string> expectedKeyInGroup = {k_BazParamKey};

  REQUIRE(params.getKeysInGroup(k_BarParamKey) == expectedKeyInGroup);

  REQUIRE(params.isParameterActive(k_FooParamKey, {}));

  Arguments args;
  args.insertOrAssign(k_BarParamKey, true);

  REQUIRE(params.isParameterActive(k_BazParamKey, args));

  args.insertOrAssign(k_BarParamKey, false);

  REQUIRE_FALSE(params.isParameterActive(k_BazParamKey, args));

  // Test multiple linked groups

  params.insertLinkableParameter(std::make_unique<ChoicesParameter>(k_BizParamKey, "Biz", "Test Parameter", 0, ChoicesParameter::ChoicesType{"Zero", "One", "Two"}));

  REQUIRE(params.size() == 4);

  params.linkParameters(k_BizParamKey, k_BazParamKey, std::make_any<ChoicesParameter::ValueType>(1));

  args.insertOrAssign(k_BarParamKey, false);
  args.insertOrAssign(k_BizParamKey, std::make_any<ChoicesParameter::ValueType>(0));
  REQUIRE_FALSE(params.isParameterActive(k_BazParamKey, args));

  args.insertOrAssign(k_BarParamKey, true);
  args.insertOrAssign(k_BizParamKey, std::make_any<ChoicesParameter::ValueType>(0));
  REQUIRE(params.isParameterActive(k_BazParamKey, args));

  args.insertOrAssign(k_BarParamKey, false);
  args.insertOrAssign(k_BizParamKey, std::make_any<ChoicesParameter::ValueType>(1));
  REQUIRE(params.isParameterActive(k_BazParamKey, args));

  args.insertOrAssign(k_BarParamKey, true);
  args.insertOrAssign(k_BizParamKey, std::make_any<ChoicesParameter::ValueType>(1));
  REQUIRE(params.isParameterActive(k_BazParamKey, args));
}

TEST_CASE("FileSystemPathParameter::MatchExtension")
{
  using ExtensionsType = FileSystemPathParameter::ExtensionsType;

  SECTION("simple single-dot match")
  {
    const ExtensionsType accepted = {".nii"};
    auto m = FileSystemPathParameter::MatchExtension("scan.nii", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".nii");
  }

  SECTION("compound .nii.gz match")
  {
    const ExtensionsType accepted = {".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("scan.nii.gz", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".nii.gz");
  }

  SECTION("longest-wins when .gz and .nii.gz are both registered")
  {
    const ExtensionsType accepted = {".gz", ".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("scan.nii.gz", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".nii.gz");
  }

  SECTION(".gz still wins for plain .gz when no compound is registered")
  {
    const ExtensionsType accepted = {".gz", ".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("archive.tar.gz", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".gz");
  }

  SECTION("case-insensitive matching on both sides")
  {
    const ExtensionsType accepted = {".NII.GZ"};
    auto m = FileSystemPathParameter::MatchExtension("Scan.nii.gz", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".NII.GZ");
  }

  SECTION("non-matching suffix returns nullopt")
  {
    const ExtensionsType accepted = {".nii", ".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("image.tif", accepted);
    REQUIRE_FALSE(m.has_value());
  }

  SECTION("empty accepted set returns nullopt")
  {
    const ExtensionsType accepted;
    auto m = FileSystemPathParameter::MatchExtension("scan.nii", accepted);
    REQUIRE_FALSE(m.has_value());
  }

  SECTION("accepted extension longer than filename is skipped, not an error")
  {
    const ExtensionsType accepted = {".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("a", accepted);
    REQUIRE_FALSE(m.has_value());
  }

  SECTION("partial stem ending in the extension still matches")
  {
    // Matching is a pure literal suffix test, consistent with how users drop
    // files that happen to end in ".nii.gz" regardless of the stem.
    const ExtensionsType accepted = {".nii.gz"};
    auto m = FileSystemPathParameter::MatchExtension("subject42.nii.gz", accepted);
    REQUIRE(unit_test::RequireValue(m) == ".nii.gz");
  }

  SECTION("file that merely contains '.gz' inside its name is not matched as .gz")
  {
    // "foo.gz.bak" should NOT match ".gz" because ".gz" is not a suffix.
    const ExtensionsType accepted = {".gz"};
    auto m = FileSystemPathParameter::MatchExtension("foo.gz.bak", accepted);
    REQUIRE_FALSE(m.has_value());
  }
}

TEST_CASE("simplnx::ArrayThreshold: Copy and move keep every setting", "[simplnx][ArrayThreshold]")
{
  ArrayThreshold source;
  source.setArrayPath(DataPath({"Data", "Values"}));
  source.setComparisonValue(2.5);
  source.setComparisonType(ArrayThreshold::ComparisonType::LessThan);
  source.setComponentIndex(2);
  source.setInverted(true);
  source.setUnionOperator(IArrayThreshold::UnionOperator::Or);

  const auto requireSameAsSource = [](const ArrayThreshold& threshold) {
    CHECK(threshold.getArrayPath() == DataPath({"Data", "Values"}));
    CHECK(threshold.getComparisonValue() == 2.5);
    CHECK(threshold.getComparisonType() == ArrayThreshold::ComparisonType::LessThan);
    CHECK(threshold.getComponentIndex() == 2);
    CHECK(threshold.isInverted());
    CHECK(threshold.getUnionOperator() == IArrayThreshold::UnionOperator::Or);
  };

  SECTION("copy assignment")
  {
    ArrayThreshold destination;
    destination = source;
    requireSameAsSource(destination);
  }
  SECTION("move construction")
  {
    ArrayThreshold copy = source;
    const ArrayThreshold destination(std::move(copy));
    requireSameAsSource(destination);
  }
  SECTION("move assignment")
  {
    ArrayThreshold copy = source;
    ArrayThreshold destination;
    destination = std::move(copy);
    requireSameAsSource(destination);
  }
}

TEST_CASE("simplnx::Dream3dImportParameter: Invalid SIMPL reader proxies", "[simplnx][Dream3dImportParameter][SIMPLConversion]")
{
  using nlohmann::json;
  json matrix = {{"Name", "Cells"}, {"Flag", 2}, {"Data Arrays", json::array({{{"Name", "Quality"}, {"Flag", 2}}})}};
  json container = {{"Name", "Scan"}, {"Flag", 2}, {"Attribute Matricies", json::array({matrix})}};
  json input = {{"InputFile", "scan.dream3d"}, {"InputFileDataContainerArrayProxy", {{"Data Containers", json::array({container})}}}};
  const auto [path, replacement, expectedCode] = GENERATE(table<std::string, json, int32>({
      {"/InputFile", nullptr, -2},
      {"/InputFileDataContainerArrayProxy", nullptr, -1},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Attribute Matricies", false, -3},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Name", "Scan/Cells", -4},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Attribute Matricies/0/Data Arrays", json::array({{{"Name", "A"}}, {{"Name", "A"}}}), -5},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Attribute Matricies/0/Data Arrays/0/Flag", "2", -6},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Flag", -1, -7},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Flag", 1.5, -7},
      {"/InputFileDataContainerArrayProxy/Data Containers/0/Flag", 256, -7},
  }));
  CAPTURE(path, replacement.dump());
  input.at(json::json_pointer(path)) = replacement;
  const auto result = simpl_conversion::DataContainerReaderFilterParameterConverter::Convert(input);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == expectedCode);
}

TEST_CASE("simplnx::Dream3dImportParameter: Saved import policy that is missing or not an integer", "[simplnx][Dream3dImportParameter]")
{
  const uint64 version = GENERATE(2, 3);
  CAPTURE(version);
  const Dream3dImportParameter::ImportData data("scan.dream3d", Dream3dImportParameter::PathImportPolicy::All, {});
  const Dream3dImportParameter parameter("file", "File", "", data);
  auto saved = parameter.toJson(data);
  saved["version"] = version;
  int32 expectedCode = 0;
  SECTION("A policy that is not an integer keeps error -5 from parameter version 2")
  {
    saved["value"]["path_import_policy"] = "All";
    expectedCode = -5;
  }
  SECTION("A missing policy")
  {
    REQUIRE(saved["value"].erase("path_import_policy") == 1);
    expectedCode = -8;
  }
  const auto result = parameter.fromJson(saved);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == expectedCode);
}

TEST_CASE("simplnx::Dream3dImportParameter: Invalid saved legacy selections", "[simplnx][Dream3dImportParameter][SIMPLConversion]")
{
  using nlohmann::json;
  Dream3dImportParameter::ImportData selection("scan.dream3d", Dream3dImportParameter::PathImportPolicy::LegacySelection, {DataPath({"Scan"}), DataPath({"Scan", "Cells"})});
  selection.legacy_excluded_containers = {"Skipped"};
  const Dream3dImportParameter parameter("file", "File", "", selection);
  auto saved = parameter.toJson(selection);
  const auto [field, replacement, expectedCode] = GENERATE(table<std::string, json, int32>({
      {"data_paths", json::array({true}), -7},
      {"path_import_policy", nullptr, -5},
      {"path_import_policy", "All", -5},
      {"path_import_policy", 259, -9},
      {"data_paths", json::array({"Scan/Cells/A/Extra"}), -10},
      {"data_paths", json::array({"Scan", "Scan"}), -11},
      {"data_paths", json::array({"Scan/Cells"}), -12},
      {"legacy_excluded_containers", json::array({"Skipped/Cells"}), -13},
      {"legacy_excluded_containers", json::array({"Skipped", "Skipped"}), -14},
      {"legacy_excluded_containers", json::array({"Scan"}), -15},
      {"legacy_excluded_containers", nullptr, -16},
      {"legacy_excluded_containers", json::array({1}), -17},
      {"data_paths", nullptr, -18},
      {"data_paths", json::array({"Scan", "Scan//Cells"}), -19},
  }));
  CAPTURE(field, replacement.dump());
  saved["value"].at(field) = replacement;
  const auto result = parameter.fromJson(saved);
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  CHECK(result.errors().front().code == expectedCode);
}
