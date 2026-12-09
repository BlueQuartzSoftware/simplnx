#include <catch2/catch.hpp>

#include "NXImageProcessing/NXImageProcessingLegacyUuids.hpp"

#include "simplnx/Core/Application.hpp"
#include "simplnx/Filter/FilterList.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/Plugin/PluginLoader.hpp"
#include "simplnx/UnitTest/RequireValue.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"

#include "NXImageProcessing/Filters/ImportFijiMontageFilter.hpp"
#include "NXImageProcessing/Filters/ReadImageFilter.hpp"
#include "NXImageProcessing/Filters/ReadImageStackFilter.hpp"
#include "NXImageProcessing/Filters/ReadMhaFileFilter.hpp"
#include "NXImageProcessing/Filters/ThresholdImageFilter.hpp"
#include "NXImageProcessing/Filters/WriteImageFilter.hpp"
#include "NXImageProcessing/NXImageProcessingPlugin.hpp"

#include "simplnx/Plugin/AbstractPlugin.hpp"

#include <nlohmann/json.hpp>

#include <memory>

using namespace nx::core;

namespace
{
nlohmann::json MakeSavedFilterNode(const Uuid& uuid, const nlohmann::json& args)
{
  nlohmann::json node;
  node["filter"] = {{"uuid", uuid.str()}, {"name", "Write Image (ITK)"}};
  node["args"] = args;
  node["comments"] = "";
  return node;
}

std::shared_ptr<FilterList> MakeNXImageProcessingOnlyFilterList()
{
  auto filterList = std::make_shared<FilterList>();
  const Result<> addResult = filterList->addPlugin(std::make_shared<InMemoryPluginLoader>(std::make_shared<NXImageProcessingPlugin>()));
  REQUIRE(addResult.valid());
  return filterList;
}
} // namespace

TEST_CASE("NXImageProcessing::Plugin exposes ITK->new Threshold redirect", "[NXImageProcessing]")
{
  // This test verifies the replacement map while both image-processing plugins are loaded.
  // The pipeline tests use isolated FilterLists to verify the fallback path.
  unit_test::LoadPlugins();
  const auto plugins = Application::Instance()->getFilterList()->getLoadedPlugins();
  const AbstractPlugin* pluginPtr = nullptr;
  for(const auto* candidatePtr : plugins)
  {
    if(candidatePtr->getName() == "NXImageProcessing")
    {
      pluginPtr = candidatePtr;
      break;
    }
  }
  REQUIRE(pluginPtr != nullptr);

  const auto replacements = pluginPtr->getFilterReplacementMap();
  const Uuid oldItkUuid = unit_test::RequireValue(Uuid::FromString("ddf222f3-4af2-4583-967d-3eb9b86e77b4"));
  const Uuid newUuid = unit_test::RequireValue(Uuid::FromString("9c8f6b2e-3a41-4e7d-b5c9-0f21a7d84e63"));

  REQUIRE(replacements.count(oldItkUuid) == 1);
  REQUIRE(replacements.at(oldItkUuid) == newUuid);
  REQUIRE(newUuid == FilterTraits<ThresholdImageFilter>::uuid);
}

TEST_CASE("NXImageProcessing::Plugin owns Write Image and exposes the ITK writer fallback", "[NXImageProcessing][WriteImageFilter]")
{
  unit_test::LoadPlugins();

  const auto plugins = Application::Instance()->getFilterList()->getLoadedPlugins();
  const AbstractPlugin* nxImageProcessingPluginPtr = nullptr;
  const AbstractPlugin* itkImageProcessingPluginPtr = nullptr;
  for(const auto* candidatePtr : plugins)
  {
    if(candidatePtr->getName() == "NXImageProcessing")
    {
      nxImageProcessingPluginPtr = candidatePtr;
    }
    else if(candidatePtr->getName() == "ITKImageProcessing")
    {
      itkImageProcessingPluginPtr = candidatePtr;
    }
  }
  REQUIRE(nxImageProcessingPluginPtr != nullptr);

  const Uuid oldItkUuid = unit_test::RequireValue(Uuid::FromString("a181ee3e-1678-4133-b9c5-a9dd7bfec62f"));
  const Uuid newUuid = FilterTraits<WriteImageFilter>::uuid;
  if(itkImageProcessingPluginPtr != nullptr)
  {
    REQUIRE(itkImageProcessingPluginPtr->createFilter(oldItkUuid) != nullptr);
  }

  REQUIRE(nxImageProcessingPluginPtr->createFilter(newUuid) != nullptr);

  const auto replacements = nxImageProcessingPluginPtr->getFilterReplacementMap();
  REQUIRE(replacements.count(oldItkUuid) == 1);
  REQUIRE(replacements.at(oldItkUuid) == newUuid);
}

TEST_CASE("NXImageProcessing::Pipeline loads the ITK writer as Write Image when ITKImageProcessing is absent", "[NXImageProcessing][WriteImageFilter][PipelineUuidRedirect]")
{
  const std::shared_ptr<FilterList> filterList = MakeNXImageProcessingOnlyFilterList();
  const Uuid oldItkUuid = unit_test::RequireValue(Uuid::FromString("a181ee3e-1678-4133-b9c5-a9dd7bfec62f"));
  REQUIRE(filterList->createFilter(oldItkUuid) == nullptr);

  nlohmann::json args;
  args[WriteImageFilter::k_Plane_Key.str()] = 2;
  args[WriteImageFilter::k_IndexOffset_Key.str()] = 37;
  const nlohmann::json node = MakeSavedFilterNode(oldItkUuid, args);

  Result<std::unique_ptr<PipelineFilter>> result = PipelineFilter::FromJson(node, *filterList);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.value()->getFilter() != nullptr);
  REQUIRE(result.value()->getFilter()->uuid() == FilterTraits<WriteImageFilter>::uuid);

  const Arguments resolvedArgs = result.value()->getArguments();
  REQUIRE(resolvedArgs.value<ChoicesParameter::ValueType>(WriteImageFilter::k_Plane_Key) == 2);
  REQUIRE(resolvedArgs.value<uint64>(WriteImageFilter::k_IndexOffset_Key) == 37);
}

// A saved pipeline keeps the legacy ITK reader UUIDs after the project removes ITKImageProcessing.
// NXImageProcessingLegacyUuids.hpp holds the one definition of each UUID, so this test and the
// replacement map cannot disagree.

TEST_CASE("NXImageProcessing::ITK reader pipeline UUID redirect (ITKImageProcessing absent)", "[NXImageProcessing][PipelineUuidRedirect]")
{
  const std::shared_ptr<FilterList> filterList = MakeNXImageProcessingOnlyFilterList();

  // Sanity: the ITK plugin is absent from this list, so a legacy reader UUID does NOT resolve
  // directly -- the redirect fallback is what must resolve it.
  REQUIRE(filterList->createFilter(nx_image_processing_legacy_uuids::k_ITKImageReader) == nullptr);

  SECTION("ITKImageReader -> ReadImage (identical parameter keys)")
  {
    nlohmann::json args;
    args[ReadImageFilter::k_ImageDataArrayPath_Key.str()] = "RedirectedImageData";
    args[ReadImageFilter::k_CellDataName_Key.str()] = "RedirectedCellData";

    const nlohmann::json node = MakeSavedFilterNode(nx_image_processing_legacy_uuids::k_ITKImageReader, args);
    Result<std::unique_ptr<PipelineFilter>> result = PipelineFilter::FromJson(node, *filterList);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    const std::unique_ptr<PipelineFilter>& pipelineFilter = result.value();
    REQUIRE(pipelineFilter->getFilter() != nullptr);
    REQUIRE(pipelineFilter->getFilter()->uuid() == FilterTraits<ReadImageFilter>::uuid);

    const Arguments resolvedArgs = pipelineFilter->getArguments();
    REQUIRE(resolvedArgs.value<std::string>(ReadImageFilter::k_ImageDataArrayPath_Key) == "RedirectedImageData");
    REQUIRE(resolvedArgs.value<std::string>(ReadImageFilter::k_CellDataName_Key) == "RedirectedCellData");
  }

  SECTION("ITKMhaFileReader -> ReadMhaFile (transform + data keys survive despite renamed C++ vars)")
  {
    nlohmann::json args;
    args[ReadMhaFileFilter::k_ImageDataArrayName_Key.str()] = "MhaRedirectedData";
    // Non-default value on a transform parameter (default is false) proves the transform-key mapping.
    args[ReadMhaFileFilter::k_ApplyImageTransformation_Key.str()] = true;

    const nlohmann::json node = MakeSavedFilterNode(nx_image_processing_legacy_uuids::k_ITKMhaFileReader, args);
    Result<std::unique_ptr<PipelineFilter>> result = PipelineFilter::FromJson(node, *filterList);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    const std::unique_ptr<PipelineFilter>& pipelineFilter = result.value();
    REQUIRE(pipelineFilter->getFilter() != nullptr);
    REQUIRE(pipelineFilter->getFilter()->uuid() == FilterTraits<ReadMhaFileFilter>::uuid);

    const Arguments resolvedArgs = pipelineFilter->getArguments();
    REQUIRE(resolvedArgs.value<std::string>(ReadMhaFileFilter::k_ImageDataArrayName_Key) == "MhaRedirectedData");
    REQUIRE(resolvedArgs.value<bool>(ReadMhaFileFilter::k_ApplyImageTransformation_Key) == true);
  }

  SECTION("ITKImportImageStack -> ReadImageStack (identical parameter keys)")
  {
    nlohmann::json args;
    args[ReadImageStackFilter::k_ImageDataArrayPath_Key.str()] = "StackRedirectedData";
    args[ReadImageStackFilter::k_CellDataName_Key.str()] = "StackRedirectedCellData";

    const nlohmann::json node = MakeSavedFilterNode(nx_image_processing_legacy_uuids::k_ITKImportImageStack, args);
    Result<std::unique_ptr<PipelineFilter>> result = PipelineFilter::FromJson(node, *filterList);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    const std::unique_ptr<PipelineFilter>& pipelineFilter = result.value();
    REQUIRE(pipelineFilter->getFilter() != nullptr);
    REQUIRE(pipelineFilter->getFilter()->uuid() == FilterTraits<ReadImageStackFilter>::uuid);

    const Arguments resolvedArgs = pipelineFilter->getArguments();
    REQUIRE(resolvedArgs.value<std::string>(ReadImageStackFilter::k_ImageDataArrayPath_Key) == "StackRedirectedData");
    REQUIRE(resolvedArgs.value<std::string>(ReadImageStackFilter::k_CellDataName_Key) == "StackRedirectedCellData");
  }

  SECTION("ITKImportFijiMontage -> ImportFijiMontage (identical parameter keys)")
  {
    nlohmann::json args;
    args[ImportFijiMontageFilter::k_DataGroupName_Key.str()] = "RedirectedMontageGroup";
    args[ImportFijiMontageFilter::k_ImageDataArrayName_Key.str()] = "RedirectedMontageImage";

    const nlohmann::json node = MakeSavedFilterNode(nx_image_processing_legacy_uuids::k_ITKImportFijiMontage, args);
    Result<std::unique_ptr<PipelineFilter>> result = PipelineFilter::FromJson(node, *filterList);
    SIMPLNX_RESULT_REQUIRE_VALID(result);

    const std::unique_ptr<PipelineFilter>& pipelineFilter = result.value();
    REQUIRE(pipelineFilter->getFilter() != nullptr);
    REQUIRE(pipelineFilter->getFilter()->uuid() == FilterTraits<ImportFijiMontageFilter>::uuid);

    const Arguments resolvedArgs = pipelineFilter->getArguments();
    REQUIRE(resolvedArgs.value<std::string>(ImportFijiMontageFilter::k_DataGroupName_Key) == "RedirectedMontageGroup");
    REQUIRE(resolvedArgs.value<std::string>(ImportFijiMontageFilter::k_ImageDataArrayName_Key) == "RedirectedMontageImage");
  }
}
