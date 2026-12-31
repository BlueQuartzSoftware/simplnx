#include "SimplnxCore/Filters/ConditionalSetValueFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/Common/StringLiteral.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/StringInterpretationUtilities.hpp"

#include <catch2/catch.hpp>
#include <nlohmann/json.hpp>
#include <nlohmann/json_fwd.hpp>
#include <nonstd/span.hpp>

#include <any>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <utility>

using namespace nx::core;
using namespace nx::core::constants;
namespace fs = std::filesystem;

namespace
{
/**
 * @brief Requires preflight to reject one replacement value for a selected array type.
 * @tparam T Specifies the selected array element type.
 * @param dataStructure Contains the selected array and mask.
 * @param selectedDataPath Array whose type constrains the replacement value.
 * @param conditionalPath Boolean mask array path.
 * @param value Replacement value text that must be outside the selected type's range.
 */
template <typename T>
void ConditionalSetValueOverFlowTest(DataStructure& dataStructure, const DataPath& selectedDataPath, const DataPath& conditionalPath, const std::string& value)
{
  ConditionalSetValueFilter filter;
  Arguments args;
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>(value));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(conditionalPath));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(selectedDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
}

/**
 * @brief Tests whether each tuple's first value equals zero.
 * @tparam T Specifies the array element type.
 * @param data Array to inspect.
 * @return True if each tested value equals zero.
 */
template <class T>
bool RequireDataArrayEqualZero(const DataArray<T>& data)
{
  usize numTuples = data.getNumberOfTuples();
  for(usize tupleIndex = 0; tupleIndex < numTuples; tupleIndex++)
  {
    if(data.at(tupleIndex) != 0.0)
    {
      return false;
    }
  }

  return true;
}

Arguments ConvertLegacyNumericArguments(float64 value, bool hasRemoveValue)
{
  const nlohmann::json arrayPath = {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "TestArray"}};
  nlohmann::json legacyJson = {{"ReplaceValue", value}};
  if(hasRemoveValue)
  {
    legacyJson["RemoveValue"] = value;
    legacyJson["SelectedArray"] = arrayPath;
  }
  else
  {
    legacyJson["ConditionalArrayPath"] = arrayPath;
    legacyJson["SelectedArrayPath"] = arrayPath;
  }

  const auto conversionResult = ConditionalSetValueFilter::FromSIMPLJson(legacyJson);
  SIMPLNX_RESULT_REQUIRE_VALID(conversionResult);
  return conversionResult.value();
}

template <typename T>
void RequireLegacyIntegerValue(float64 value, bool hasRemoveValue, T expected)
{
  const auto args = ConvertLegacyNumericArguments(value, hasRemoveValue);
  for(const auto key : std::array<StringLiteralType, 2>{ConditionalSetValueFilter::k_ReplaceValue_Key, ConditionalSetValueFilter::k_RemoveValue_Key})
  {
    if(!hasRemoveValue && key.view() == ConditionalSetValueFilter::k_RemoveValue_Key.view())
    {
      continue;
    }
    const auto text = args.value<std::string>(key);
    CAPTURE(value, text, expected, hasRemoveValue);
    const auto result = string_interpretation_utilities::Convert<T>(text);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK((result.value() == expected));
  }
}

template <typename T>
void RequireLegacyIntegerError(float64 value, bool hasRemoveValue, int32 expectedCode)
{
  const auto args = ConvertLegacyNumericArguments(value, hasRemoveValue);
  for(const auto key : std::array<StringLiteralType, 2>{ConditionalSetValueFilter::k_ReplaceValue_Key, ConditionalSetValueFilter::k_RemoveValue_Key})
  {
    if(!hasRemoveValue && key.view() == ConditionalSetValueFilter::k_RemoveValue_Key.view())
    {
      continue;
    }
    const auto text = args.value<std::string>(key);
    CAPTURE(value, text, expectedCode, hasRemoveValue);
    const auto result = string_interpretation_utilities::Convert<T>(text);
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().size() == 1));
    CHECK((result.errors().front().code == expectedCode));
  }
}

Arguments ConvertLegacyBooleanArguments(float64 removeValue, bool masked, float64 replaceValue)
{
  const nlohmann::json selectedPath = {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "TestArray"}};
  nlohmann::json legacyJson = {{"ReplaceValue", replaceValue}};
  if(masked)
  {
    legacyJson["SelectedArrayPath"] = selectedPath;
    legacyJson["ConditionalArrayPath"] = {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "Mask"}};
  }
  else
  {
    legacyJson["SelectedArray"] = selectedPath;
    legacyJson["RemoveValue"] = removeValue;
  }
  const auto conversionResult = ConditionalSetValueFilter::FromSIMPLJson(legacyJson);
  SIMPLNX_RESULT_REQUIRE_VALID(conversionResult);
  auto args = conversionResult.value();
  // Legacy conversion does not set this flag. Select the mask explicitly to test masked execution.
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(masked));
  return args;
}

template <typename Execute>
void RequireBooleanExecution(const Arguments& args, bool removeTruth, bool replaceTruth, bool masked, bool outOfCore, const Execute& execute)
{
  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "DataContainer");
  REQUIRE((groupPtr != nullptr));
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "CellData", {4}, groupPtr->getId());
  REQUIRE((cellDataPtr != nullptr));
  const DataPath selectedPath({"DataContainer", "CellData", "TestArray"});
  const DataPath maskPath = selectedPath.replaceName("Mask");
  auto selectedStore = data_store_utilities::CreateDataStore<bool>(dataStructure, selectedPath, {4}, {1});
  auto maskStore = data_store_utilities::CreateDataStore<bool>(dataStructure, maskPath, {4}, {1});
  REQUIRE((selectedStore != nullptr));
  REQUIRE((maskStore != nullptr));
  auto* selectedPtr = BoolArrayType::Create(dataStructure, "TestArray", selectedStore, cellDataPtr->getId());
  auto* maskPtr = BoolArrayType::Create(dataStructure, "Mask", maskStore, cellDataPtr->getId());
  REQUIRE((selectedPtr != nullptr));
  REQUIRE((maskPtr != nullptr));
  const auto expectedStore = outOfCore ? IDataStore::StoreType::OutOfCore : IDataStore::StoreType::InMemory;
  REQUIRE((selectedStore->getStoreType() == expectedStore));
  REQUIRE((maskStore->getStoreType() == expectedStore));
  if(outOfCore)
  {
    REQUIRE((selectedStore->getDataFormat() == "HDF5-OOC"));
    REQUIRE((maskStore->getDataFormat() == "HDF5-OOC"));
  }
  const std::array<bool, 4> initial = {false, true, false, true};
  const std::array<bool, 4> mask = {true, true, false, false};
  const auto initializeValues = selectedStore->copyFromBuffer(0, nonstd::span<const bool>(initial.data(), initial.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(initializeValues);
  const auto initializeMask = maskStore->copyFromBuffer(0, nonstd::span<const bool>(mask.data(), mask.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(initializeMask);

  const ConditionalSetValueFilter filter;
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto execution = execute(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(execution.result);
  std::array<bool, 4> actual = {};
  const auto readValues = selectedStore->copyIntoBuffer(0, nonstd::span<bool>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readValues);
  for(usize index = 0; index < initial.size(); ++index)
  {
    CAPTURE(index, removeTruth, replaceTruth, masked, outOfCore);
    const bool shouldReplace = masked ? mask.at(index) : initial.at(index) == removeTruth;
    const bool expected = shouldReplace ? replaceTruth : initial.at(index);
    CHECK((actual.at(index) == expected));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Mask tuple counts", "[SimplnxCore][ConditionalSetValueFilter][TupleCount]")
{
  using FilterType = ConditionalSetValueFilter;
  const auto [maskCount, useMask] = GENERATE(table<usize, bool>({{0, true}, {1, true}, {2, true}, {3, true}, {1, false}}));
  CAPTURE(maskCount, useMask);
  DataStructure dataStructure;
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", {1, 2});
  REQUIRE(cellsPtr != nullptr);
  unit_test::CreateTestDataArray<float32>(dataStructure, "Values", {1, 2}, {3}, cellsPtr->getId());
  const auto maskPath = unit_test::CreateCellTupleCountInput<uint8>(dataStructure, {maskCount}, 1);

  FilterType filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(FilterType::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Cells", "Values"})));
  args.insertOrAssign(FilterType::k_UseConditional_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(FilterType::k_ConditionalArrayPath_Key, std::make_any<DataPath>(maskPath));

  if(useMask && maskCount != 2)
  {
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    const auto& error = result.output_actions.errors().front();
    CHECK(error.code == -96000);
    CHECK(error.message ==
          fmt::format("**Attribute Array** 'Cells/Values' has 2 tuples and **Conditional Array** '{}' has {} tuples. Select arrays with the same number of tuples.", maskPath.toString(), maskCount));
  }
  else
  {
    const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
    CAPTURE(scenario);
    unit_test::AlgorithmTestScope scope(scenario);
    const auto result = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  }
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Missing/Empty DataPaths", "[ConditionalSetValueFilter]")
{
  unit_test::LoadPlugins();

  DataStructure dataStructure = unit_test::CreateDataStructure();
  Arguments args;
  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});

  ConditionalSetValueFilter filter;

  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));

  // Empty replacement text must fail before array paths are available.
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>(""));
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(!preflightResult.output_actions.valid());

  // Nonnumeric replacement text must fail before array paths are available.
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("asfasdf"));
  preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(!preflightResult.output_actions.valid());

  // Valid replacement text still requires both selected and conditional arrays.
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("5.0"));
  preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(!preflightResult.output_actions.valid());

  // A conditional array alone is not sufficient.
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray})));
  preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(!preflightResult.output_actions.valid());

  // Both required paths make the configuration valid.
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));
  preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.valid() == true);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Test Algorithm Bool", "[ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure = unit_test::CreateDataStructure();
  DataPath ebsdScanPath = DataPath({k_SmallIN100, k_EbsdScanData});
  DataPath geomPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ImageGeometry});
  std::shared_ptr<ImageGeom> imageGeometry = dataStructure.getSharedDataAs<ImageGeom>(geomPath);
  nx::core::SizeVec3Type imageGeomDims = imageGeometry->getDimensions();

  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});
  DataObject* ciDataObjectPtr = dataStructure.getData(ciDataPath);

  DataArray<float32>* ciDataArrayPtr = dynamic_cast<Float32ArrayType*>(ciDataObjectPtr);
  // Initialize the selected values before conditional replacement.
  ciDataArrayPtr->fill(10.0);

  // A true mask selects every tuple.
  ShapeType tupleShape = {imageGeomDims[2], imageGeomDims[1], imageGeomDims[0]};

  BoolArrayType& conditionalArray = dataStructure.getDataRefAs<BoolArrayType>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray}));
  conditionalArray.fill(true);

  ConditionalSetValueFilter filter;
  Arguments args;
  // Replace all selected values with zero.
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("0.0"));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray})));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(RequireDataArrayEqualZero(*ciDataArrayPtr));

  // The optional output supports manual inspection of the replaced values.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/ConditionalSetValueTest.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Test Algorithm UInt8", "[ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure = unit_test::CreateDataStructure();
  DataPath ebsdScanPath = DataPath({k_SmallIN100, k_EbsdScanData});
  DataPath geomPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ImageGeometry});
  const ImageGeom& imageGeometry = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  nx::core::SizeVec3Type imageGeomDims = imageGeometry.getDimensions();

  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});
  auto& float32DataArray = dataStructure.getDataRefAs<Float32ArrayType>(ciDataPath);
  // Initialize the selected values before conditional replacement.
  float32DataArray.fill(10.0);

  // A true mask selects every tuple.
  ShapeType tupleShape = {imageGeomDims[2], imageGeomDims[1], imageGeomDims[0]};
  BoolArrayType& conditionalArray = dataStructure.getDataRefAs<BoolArrayType>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray}));
  conditionalArray.fill(true);

  ConditionalSetValueFilter filter;
  Arguments args;
  // Replace all selected values with zero.
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("0.0"));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray})));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(RequireDataArrayEqualZero(float32DataArray));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Test Algorithm Int8", "[ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure = unit_test::CreateDataStructure();
  DataPath ebsdScanPath = DataPath({k_SmallIN100, k_EbsdScanData});
  DataPath geomPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ImageGeometry});
  const ImageGeom& imageGeometry = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  nx::core::SizeVec3Type imageGeomDims = imageGeometry.getDimensions();

  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});
  auto& float32DataArray = dataStructure.getDataRefAs<Float32ArrayType>(ciDataPath);
  // Initialize the selected values before conditional replacement.
  float32DataArray.fill(10.0);

  // A true mask selects every tuple.
  ShapeType tupleShape = {imageGeomDims[2], imageGeomDims[1], imageGeomDims[0]};
  BoolArrayType& conditionalArray = dataStructure.getDataRefAs<BoolArrayType>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray}));
  conditionalArray.fill(true);

  ConditionalSetValueFilter filter;
  Arguments args;
  // Replace all selected values with zero.
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("0.0"));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray})));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(RequireDataArrayEqualZero(float32DataArray));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Overflow/Underflow", "[ConditionalSetValueFilter]")
{
  unit_test::LoadPlugins();

  std::vector<size_t> imageDims = {40, 60, 80};
  FloatVec3Type imageSpacing = {0.10F, 2.0F, 33.0F};
  FloatVec3Type imageOrigin = {
      0.0f,
      22.0f,
      77.0f,
  };
  DataStructure dataStructure = unit_test::CreateAllPrimitiveTypes(imageDims);

  // Create arrays of each numeric type for the range checks.
  DataGroup* levelOneGroupPtr = dataStructure.getDataAs<DataGroup>(DataPath({k_LevelZero, k_LevelOne}));
  REQUIRE(levelOneGroupPtr != nullptr);
  DataGroup* levelTwoGroupPtr = dataStructure.getDataAs<DataGroup>(DataPath({k_LevelZero, k_LevelTwo}));
  REQUIRE(levelTwoGroupPtr != nullptr);

  unit_test::AddImageGeometry(dataStructure, imageDims, imageSpacing, imageOrigin, *levelOneGroupPtr);
  unit_test::AddImageGeometry(dataStructure, imageDims, imageSpacing, imageOrigin, *levelTwoGroupPtr);

  // A true mask makes each range check reach the selected array.
  ShapeType tupleShape = {imageDims[2], imageDims[1], imageDims[0]};
  BoolArrayType* conditionalArray1Ptr = unit_test::CreateTestDataArray<bool>(dataStructure, k_ConditionalArray, tupleShape, {1}, levelOneGroupPtr->getId());
  conditionalArray1Ptr->fill(true);
  BoolArrayType* conditionalArray2Ptr = unit_test::CreateTestDataArray<bool>(dataStructure, k_ConditionalArray, tupleShape, {1}, levelTwoGroupPtr->getId());
  conditionalArray2Ptr->fill(true);

  DataPath conditionalDataPath({k_LevelZero, k_LevelOne, k_ConditionalArray});

  DataPath selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Int8DataSet});
  ConditionalSetValueOverFlowTest<int8>(dataStructure, selectedDataPath, conditionalDataPath, "-130"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<int8>(dataStructure, selectedDataPath, conditionalDataPath, "130");  // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Uint8DataSet});
  ConditionalSetValueOverFlowTest<uint8>(dataStructure, selectedDataPath, conditionalDataPath, "-1");  // The value is below the supported range.
  ConditionalSetValueOverFlowTest<uint8>(dataStructure, selectedDataPath, conditionalDataPath, "260"); // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Int16DataSet});
  ConditionalSetValueOverFlowTest<int16>(dataStructure, selectedDataPath, conditionalDataPath, "-32770"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<int16>(dataStructure, selectedDataPath, conditionalDataPath, "32770");  // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Uint16DataSet});
  ConditionalSetValueOverFlowTest<uint16>(dataStructure, selectedDataPath, conditionalDataPath, "-1");    // The value is below the supported range.
  ConditionalSetValueOverFlowTest<uint16>(dataStructure, selectedDataPath, conditionalDataPath, "65537"); // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Int32DataSet});
  ConditionalSetValueOverFlowTest<int32>(dataStructure, selectedDataPath, conditionalDataPath, "-2147483649"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<int32>(dataStructure, selectedDataPath, conditionalDataPath, "2147483649");  // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Uint32DataSet});
  ConditionalSetValueOverFlowTest<uint32>(dataStructure, selectedDataPath, conditionalDataPath, "-1");         // The value is below the supported range.
  ConditionalSetValueOverFlowTest<uint32>(dataStructure, selectedDataPath, conditionalDataPath, "4294967297"); // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Int64DataSet});
  ConditionalSetValueOverFlowTest<int64>(dataStructure, selectedDataPath, conditionalDataPath, "-92233720368547758080"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<int64>(dataStructure, selectedDataPath, conditionalDataPath, "92233720368547758080");  // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Uint64DataSet});
  ConditionalSetValueOverFlowTest<uint64>(dataStructure, selectedDataPath, conditionalDataPath, "-1");                    // The value is below the supported range.
  ConditionalSetValueOverFlowTest<uint64>(dataStructure, selectedDataPath, conditionalDataPath, "184467440737095516150"); // The value is above the supported range.

#if defined(WIN32) || defined(__WIN32__) || defined(_WIN32) || defined(_MSC_VER)
  /*
   * Windows string conversion accepts the selected subnormal values. Unix-like
   * conversion reports underflow for these values. Run these platform-specific
   * underflow expectations only on non-Windows systems.
   */
#else
  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Float32DataSet});
  ConditionalSetValueOverFlowTest<float32>(dataStructure, selectedDataPath, conditionalDataPath, "1.17549e-039");  // The value is below the supported range.
  ConditionalSetValueOverFlowTest<float32>(dataStructure, selectedDataPath, conditionalDataPath, "3.40282e+039");  // The value is above the supported range.
  ConditionalSetValueOverFlowTest<float32>(dataStructure, selectedDataPath, conditionalDataPath, "-1.17549e-039"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<float32>(dataStructure, selectedDataPath, conditionalDataPath, "-3.40282e+039"); // The value is above the supported range.

  selectedDataPath = DataPath({k_LevelZero, k_LevelOne, k_Float64DataSet});
  ConditionalSetValueOverFlowTest<float64>(dataStructure, selectedDataPath, conditionalDataPath, "2.22507e-309");  // The value is below the supported range.
  ConditionalSetValueOverFlowTest<float64>(dataStructure, selectedDataPath, conditionalDataPath, "1.79769e+309");  // The value is above the supported range.
  ConditionalSetValueOverFlowTest<float64>(dataStructure, selectedDataPath, conditionalDataPath, "-2.22507e-309"); // The value is below the supported range.
  ConditionalSetValueOverFlowTest<float64>(dataStructure, selectedDataPath, conditionalDataPath, "-1.79769e+309"); // The value is above the supported range.
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: No Conditional", "[ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  ConditionalSetValueFilter filter;
  Arguments args;

  DataStructure dataStructure = unit_test::CreateDataStructure();
  DataPath ebsdScanPath = DataPath({k_SmallIN100, k_EbsdScanData});
  DataPath geomPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ImageGeometry});
  std::shared_ptr<ImageGeom> imageGeometry = dataStructure.getSharedDataAs<ImageGeom>(geomPath);

  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});

  auto* ciDataArrayPtr = dataStructure.getDataAs<Float32ArrayType>(ciDataPath);
  // Initialize the selected values before unconditional replacement.
  ciDataArrayPtr->fill(10.0);

  const std::string removeStr = "10.0";
  const auto removeVal = static_cast<float32>(string_interpretation_utilities::Convert<float32>(removeStr).value());

  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(false));
  args.insertOrAssign(ConditionalSetValueFilter::k_RemoveValue_Key, std::make_any<std::string>(removeStr));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("0.0"));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& alteredArray = dataStructure.getDataRefAs<Float32ArrayType>(ciDataPath);

  for(const auto& value : alteredArray)
  {
    REQUIRE(value != removeVal);
  }

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Test Inverted Mask Algorithm Bool", "[ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  DataStructure dataStructure = unit_test::CreateDataStructure();
  DataPath ebsdScanPath = DataPath({k_SmallIN100, k_EbsdScanData});
  DataPath geomPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ImageGeometry});
  const ImageGeom& imageGeometry = dataStructure.getDataRefAs<ImageGeom>(geomPath);
  nx::core::SizeVec3Type imageGeomDims = imageGeometry.getDimensions();

  DataPath ciDataPath = DataPath({k_SmallIN100, k_EbsdScanData, k_ConfidenceIndex});
  auto& float32DataArray = dataStructure.getDataRefAs<Float32ArrayType>(ciDataPath);
  // Initialize the selected values before inverted-mask replacement.
  float32DataArray.fill(10.0);

  // A false mask selects every tuple when mask inversion is enabled.
  ShapeType tupleShape = {imageGeomDims[2], imageGeomDims[1], imageGeomDims[0]};
  BoolArrayType& conditionalArray = dataStructure.getDataRefAs<BoolArrayType>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray}));
  conditionalArray.fill(false);

  ConditionalSetValueFilter filter;
  Arguments args;
  // Replace all inverted-mask selections with zero.
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_InvertMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>("0.0"));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({k_SmallIN100, k_EbsdScanData, k_ConditionalArray})));
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(ciDataPath));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  REQUIRE(RequireDataArrayEqualZero(float32DataArray));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Legacy numeric arguments preserve precision", "[SimplnxCore][ConditionalSetValueFilter][BackwardsCompatibility]")
{
  const bool hasRemoveValue = GENERATE(true, false);
  for(const auto& [removeValue, replaceValue] : std::array<std::pair<float64, float64>, 2>{{{1e-7, -1e-7}, {1.0000000596046446, -13.25}}})
  {
    CAPTURE(hasRemoveValue, removeValue, replaceValue);
    const nlohmann::json arrayPath = {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "TestArray"}};
    nlohmann::json legacyJson = {{"ReplaceValue", replaceValue}};
    if(hasRemoveValue)
    {
      legacyJson["RemoveValue"] = removeValue;
      legacyJson["SelectedArray"] = arrayPath;
    }
    else
    {
      legacyJson["ConditionalArrayPath"] = arrayPath;
      legacyJson["SelectedArrayPath"] = arrayPath;
    }

    const auto conversionResult = ConditionalSetValueFilter::FromSIMPLJson(legacyJson);
    SIMPLNX_RESULT_REQUIRE_VALID(conversionResult);
    const auto& args = conversionResult.value();
    const auto replacementResult = string_interpretation_utilities::Convert<float64>(args.value<std::string>(ConditionalSetValueFilter::k_ReplaceValue_Key));
    SIMPLNX_RESULT_REQUIRE_VALID(replacementResult);
    CHECK((replacementResult.value() == replaceValue));
    if(hasRemoveValue)
    {
      const auto removalResult = string_interpretation_utilities::Convert<float64>(args.value<std::string>(ConditionalSetValueFilter::k_RemoveValue_Key));
      SIMPLNX_RESULT_REQUIRE_VALID(removalResult);
      CHECK((removalResult.value() == removeValue));
    }
  }
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Legacy Float32 midpoint rounding", "[SimplnxCore][ConditionalSetValueFilter][BackwardsCompatibility]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  // The first tie rounds down to an even significand. The next tie rounds up.
  constexpr float64 k_Midpoint = 0x1.000001p0;
  constexpr float32 k_Lower = 1.0F;
  constexpr float32 k_Upper = 0x1.000002p0F;
  const auto [legacyValue, expected, other] = GENERATE_COPY(table<float64, float32, float32>({
      {std::nextafter(k_Midpoint, 0.0), k_Lower, k_Upper},
      {k_Midpoint, k_Lower, k_Upper},
      {std::nextafter(k_Midpoint, 2.0), k_Upper, k_Lower},
      {0x1.000003p0, 0x1.000004p0F, k_Upper},
      {0x1.000001p-30, 0x1p-30F, 0x1.000002p-30F},
  }));
  CAPTURE(scenario, legacyValue, expected, other);

  const nlohmann::json arrayPath = {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "TestArray"}};
  const auto args = ConditionalSetValueFilter::FromSIMPLJson({{"SelectedArray", arrayPath}, {"RemoveValue", -legacyValue}, {"ReplaceValue", legacyValue}});
  SIMPLNX_RESULT_REQUIRE_VALID(args);

  DataStructure dataStructure;
  auto* groupPtr = DataGroup::Create(dataStructure, "DataContainer");
  REQUIRE(groupPtr != nullptr);
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, "CellData", {2}, groupPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  auto* valuesPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "TestArray", {2}, {1}, cellDataPtr->getId());
  REQUIRE(valuesPtr != nullptr);
  (*valuesPtr)[0] = -expected;
  (*valuesPtr)[1] = -other;

  const ConditionalSetValueFilter filter;
  const auto result = scope.executeFilter(filter, dataStructure, args.value());
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  CHECK((*valuesPtr)[0] == expected);
  CHECK((*valuesPtr)[1] == -other);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Legacy numeric arguments retain integer interpretation", "[SimplnxCore][ConditionalSetValueFilter][BackwardsCompatibility]")
{
  const bool hasRemoveValue = GENERATE(true, false);
  RequireLegacyIntegerValue<int64>(1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<int64>(-1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<int8>(1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<int8>(-1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<uint64>(1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<uint8>(1e-7, hasRemoveValue, 0);
  RequireLegacyIntegerValue<int64>(1e18, hasRemoveValue, 1000000000000000000);
  RequireLegacyIntegerValue<uint64>(1e18, hasRemoveValue, 1000000000000000000ULL);
  RequireLegacyIntegerValue<int64>(1000000000000000256.0, hasRemoveValue, 1000000000000000256);
  RequireLegacyIntegerValue<uint64>(1000000000000000256.0, hasRemoveValue, 1000000000000000256ULL);
  RequireLegacyIntegerValue<int64>(-9223372036854775808.0, hasRemoveValue, std::numeric_limits<int64>::lowest());
  RequireLegacyIntegerError<int64>(9223372036854775808.0, hasRemoveValue, -10352);
  RequireLegacyIntegerError<int64>(-9223372036854777856.0, hasRemoveValue, -10352);
  RequireLegacyIntegerError<uint64>(18446744073709551616.0, hasRemoveValue, -10352);
  RequireLegacyIntegerError<uint64>(-1e-7, hasRemoveValue, -10350);
  RequireLegacyIntegerError<int8>(1e18, hasRemoveValue, -10353);
  RequireLegacyIntegerError<uint8>(1e18, hasRemoveValue, -10353);
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Legacy Boolean numeric execution", "[SimplnxCore][ConditionalSetValueFilter][BackwardsCompatibility]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  for(const auto& [value, truth] : std::array<std::pair<float64, bool>, 6>{{{0.99999999, true}, {-0.99999999, true}, {1e-7, true}, {-1e-7, true}, {0.0, false}, {-0.0, false}}})
  {
    CAPTURE(value, truth);
    for(const bool masked : {false, true})
    {
      const auto args = ConvertLegacyBooleanArguments(0.0, masked, value);
      RequireBooleanExecution(args, false, truth, masked, false,
                              [&](const auto& filter, auto& dataStructure, const auto& executionArgs) { return scope.executeFilter(filter, dataStructure, executionArgs); });
    }
    const auto args = ConvertLegacyBooleanArguments(value, false, truth ? 0.0 : 1.0);
    RequireBooleanExecution(args, truth, !truth, false, false,
                            [&](const auto& filter, auto& dataStructure, const auto& executionArgs) { return scope.executeFilter(filter, dataStructure, executionArgs); });
  }
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Boolean text execution controls", "[SimplnxCore][ConditionalSetValueFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  for(const auto& [text, truth] : std::array<std::pair<std::string, bool>, 10>{
          {{"TRUE", true}, {"True", true}, {"true", true}, {"FALSE", false}, {"False", false}, {"false", false}, {"not numeric", true}, {"0suffix", false}, {"1e-999", true}, {"-1e-999", true}}})
  {
    CAPTURE(text, truth);
    for(const bool masked : {false, true})
    {
      auto args = ConvertLegacyBooleanArguments(0.0, masked, 0.0);
      args.insertOrAssign(ConditionalSetValueFilter::k_ReplaceValue_Key, std::make_any<std::string>(text));
      RequireBooleanExecution(args, false, truth, masked, false,
                              [&](const auto& filter, auto& dataStructure, const auto& executionArgs) { return scope.executeFilter(filter, dataStructure, executionArgs); });
    }
    auto args = ConvertLegacyBooleanArguments(0.0, false, truth ? 0.0 : 1.0);
    args.insertOrAssign(ConditionalSetValueFilter::k_RemoveValue_Key, std::make_any<std::string>(text));
    RequireBooleanExecution(args, truth, !truth, false, false,
                            [&](const auto& filter, auto& dataStructure, const auto& executionArgs) { return scope.executeFilter(filter, dataStructure, executionArgs); });
  }
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: real-store legacy Boolean execution", "[SimplnxCore][ConditionalSetValueFilter][.OocStoreContract]")
{
  REQUIRE((Application::GetOrCreateInstance()->getIOManager("HDF5-OOC") != nullptr));
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  for(const bool masked : {false, true})
  {
    const auto args = ConvertLegacyBooleanArguments(0.0, masked, 0.99999999);
    RequireBooleanExecution(args, false, true, masked, true, [](const auto& filter, auto& dataStructure, const auto& executionArgs) { return filter.execute(dataStructure, executionArgs); });
  }
  const auto args = ConvertLegacyBooleanArguments(-0.99999999, false, 0.0);
  RequireBooleanExecution(args, true, false, false, true, [](const auto& filter, auto& dataStructure, const auto& executionArgs) { return filter.execute(dataStructure, executionArgs); });
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ConditionalSetValueFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ConditionalSetValueFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ConditionalSetValueFilter>::uuid);
  CHECK(args.value<DataPath>(ConditionalSetValueFilter::k_SelectedArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ConditionalSetValueFilter::k_ConditionalArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  const auto replacementResult = string_interpretation_utilities::Convert<float64>(args.value<std::string>(ConditionalSetValueFilter::k_ReplaceValue_Key));
  SIMPLNX_RESULT_REQUIRE_VALID(replacementResult);
  CHECK((replacementResult.value() == 3.5));
}

TEST_CASE("SimplnxCore::ConditionalSetValueFilter: Value To Replace is checked only without a mask", "[SimplnxCore][ConditionalSetValueFilter]")
{
  const bool useMask = GENERATE(false, true);
  const auto [removeValue, expectedCode] = GENERATE(table<std::string, int32>({{"", -124}, {"abc", -126}}));
  CAPTURE(useMask, removeValue);
  DataStructure dataStructure;
  auto* cellsPtr = AttributeMatrix::Create(dataStructure, "Cells", {4});
  REQUIRE(cellsPtr != nullptr);
  unit_test::CreateTestDataArray<int32>(dataStructure, "Values", {4}, {1}, cellsPtr->getId());
  unit_test::CreateTestDataArray<uint8>(dataStructure, "Mask", {4}, {1}, cellsPtr->getId());

  const ConditionalSetValueFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(ConditionalSetValueFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Cells", "Values"})));
  args.insertOrAssign(ConditionalSetValueFilter::k_ConditionalArrayPath_Key, std::make_any<DataPath>(DataPath({"Cells", "Mask"})));
  args.insertOrAssign(ConditionalSetValueFilter::k_UseConditional_Key, std::make_any<bool>(useMask));
  args.insertOrAssign(ConditionalSetValueFilter::k_RemoveValue_Key, std::make_any<std::string>(removeValue));
  const auto result = filter.preflight(dataStructure, args);
  if(useMask)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    CHECK(result.output_actions.errors()[0].code == expectedCode);
  }
}
