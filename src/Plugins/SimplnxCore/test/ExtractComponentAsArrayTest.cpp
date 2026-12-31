#include "SimplnxCore/Filters/ExtractComponentAsArrayFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Parameters/ArrayCreationParameter.hpp"
#include "simplnx/Parameters/NumberParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <catch2/catch.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>
#include <nonstd/span.hpp>

namespace fs = std::filesystem;
using namespace nx::core;

namespace
{
const std::string k_ExtractedComponents("Extracted Components");

const DataPath k_QuatsPath({constants::k_DataContainer, constants::k_EbsdScanData, constants::k_Quats});
const DataPath k_ExtractedComponentsPath({constants::k_DataContainer, constants::k_EbsdScanData, k_ExtractedComponents});

const fs::path k_BaseDataFilePath = fs::path(fmt::format("{}/6_6_find_feature_centroids.dream3d", unit_test::k_TestFilesDir));
} // namespace

TEST_CASE("SimplnxCore::ExtractComponentAsArrayFilter: Valid filter execution", "[SimplnxCore][ExtractComponentAsArrayFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  unit_test::LoadPlugins();

  // Configure the filter arguments.
  ExtractComponentAsArrayFilter filter;

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_feature_centroids.tar.gz", "6_6_find_feature_centroids.dream3d");

  DataStructure alteredDs = unit_test::LoadDataStructure(k_BaseDataFilePath);
  const int32 removeCompIndex = 1;

  Arguments args;

  args.insertOrAssign(ExtractComponentAsArrayFilter::k_MoveComponentsToNewArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_RemoveComponentsFromArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_CompNumber_Key, std::make_any<int32>(removeCompIndex));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(k_QuatsPath));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_NewArrayName_Key, std::make_any<std::string>(k_ExtractedComponents));

  auto preflightResult = filter.preflight(alteredDs, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  auto executeResult = scope.executeFilter(filter, alteredDs, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // Load a clean copy of the datastructure prior to resize because original array is terminated after execution
  DataStructure unalteredDs = unit_test::LoadDataStructure(k_BaseDataFilePath);
  const auto& originalQuatsArray = unalteredDs.getDataRefAs<Float32ArrayType>(k_QuatsPath); // clean array [exemplar]

  const auto& reducedQuatsArray = alteredDs.getDataRefAs<Float32ArrayType>(k_QuatsPath);
  const auto& extractedComponentsArray = alteredDs.getDataRefAs<Float32ArrayType>(k_ExtractedComponentsPath);

  const usize originalTupleCount = originalQuatsArray.getNumberOfTuples();
  REQUIRE(originalTupleCount == reducedQuatsArray.getNumberOfTuples());
  REQUIRE(originalTupleCount == extractedComponentsArray.getNumberOfTuples());

  const usize originalCompCount = originalQuatsArray.getNumberOfComponents();
  const usize reducedCompCount = reducedQuatsArray.getNumberOfComponents();
  REQUIRE((originalCompCount - 1) == reducedCompCount);
  REQUIRE(1 == extractedComponentsArray.getNumberOfComponents());

  usize extractedIndex = 0;
  for(usize tupleIndex = 0; tupleIndex < originalTupleCount; tupleIndex++)
  {
    for(usize compIndex = 0; compIndex < originalCompCount; compIndex++)
    {
      usize originalIndex = tupleIndex * originalCompCount + compIndex;
      usize reducedIndex = tupleIndex * reducedCompCount + compIndex;
      if(compIndex == removeCompIndex)
      {
        REQUIRE(originalQuatsArray[originalIndex] == extractedComponentsArray[extractedIndex]);
        extractedIndex++;
      }
      else
      {
        if(compIndex > removeCompIndex)
        {
          REQUIRE(originalQuatsArray[originalIndex] == reducedQuatsArray[reducedIndex - 1]); // account for having one less comp
        }
        else
        {
          REQUIRE(originalQuatsArray[originalIndex] == reducedQuatsArray[reducedIndex]);
        }
      }
    }
  }

  unit_test::CheckArraysInheritTupleDims(alteredDs);
}

TEST_CASE("SimplnxCore::ExtractComponentAsArrayFilter: InValid filter execution", "[SimplnxCore][ExtractComponentAsArrayFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_feature_centroids.tar.gz", "6_6_find_feature_centroids.dream3d");

  // The array has four components, so 4 is the first index past the end.
  const int32 invalidIndex = GENERATE(-1, 4, 5);
  CAPTURE(invalidIndex);

  // Configure the filter arguments.
  ExtractComponentAsArrayFilter filter;
  DataStructure dataStructure = unit_test::LoadDataStructure(k_BaseDataFilePath);
  Arguments args;

  args.insertOrAssign(ExtractComponentAsArrayFilter::k_MoveComponentsToNewArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_RemoveComponentsFromArray_Key, std::make_any<bool>(true));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_CompNumber_Key, std::make_any<int32>(invalidIndex));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(k_QuatsPath));
  args.insertOrAssign(ExtractComponentAsArrayFilter::k_NewArrayName_Key, std::make_any<std::string>(k_ExtractedComponents));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  CHECK(preflightResult.output_actions.errors()[0].code == -45631);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ExtractComponentAsArrayFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ExtractComponentAsArrayFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ExtractComponentAsArrayFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ExtractComponentAsArrayFilter>::uuid);
  CHECK(args.value<int32>(ExtractComponentAsArrayFilter::k_CompNumber_Key) == 5);
  CHECK(args.value<DataPath>(ExtractComponentAsArrayFilter::k_SelectedArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<std::string>(ExtractComponentAsArrayFilter::k_NewArrayName_Key) == "TestName");
  // The legacy filter copied the component and left the source array unchanged.
  CHECK(args.value<bool>(ExtractComponentAsArrayFilter::k_MoveComponentsToNewArray_Key) == true);
  CHECK(args.value<bool>(ExtractComponentAsArrayFilter::k_RemoveComponentsFromArray_Key) == false);
}

TEST_CASE("SimplnxCore::ExtractComponentAsArrayFilter: Convert legacy RemoveComponentFromArray", "[SimplnxCore][ExtractComponentAsArrayFilter][BackwardsCompatibility]")
{
  const bool saveRemoved = GENERATE(false, true);
  CAPTURE(saveRemoved);
  const nlohmann::json json = {{"CompNumber", 1},
                               {"SelectedArrayPath", {{"Data Container Name", "DataContainer"}, {"Attribute Matrix Name", "CellData"}, {"Data Array Name", "TestArray"}}},
                               {"NewArrayArrayName", "Removed"},
                               {"ReducedArrayArrayName", "Reduced"},
                               {"SaveRemovedComponent", saveRemoved ? 1 : 0}};
  const auto result = ExtractComponentAsArrayFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const auto& args = result.value();
  CHECK(args.value<bool>(ExtractComponentAsArrayFilter::k_MoveComponentsToNewArray_Key) == saveRemoved);
  CHECK(args.value<bool>(ExtractComponentAsArrayFilter::k_RemoveComponentsFromArray_Key) == true);
  CHECK(args.value<std::string>(ExtractComponentAsArrayFilter::k_NewArrayName_Key) == "Removed");
  // The reduced array takes the source array's name, so the conversion must report the legacy name.
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings()[0].code == -45632);
  CHECK(result.warnings()[0].message.find("Reduced") != std::string::npos);
}
