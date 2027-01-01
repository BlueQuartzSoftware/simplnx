#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <array>
#include <catch2/catch.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/NeighborList.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/ComputeFeatureClustering.hpp"
#include "SimplnxCore/Filters/ComputeFeatureClusteringFilter.hpp"

using namespace nx::core;
using namespace nx::core::constants;
using namespace nx::core::unit_test;
namespace fs = std::filesystem;

namespace
{
const std::string k_ExemplarClusteringList = "ClusteringList";
const std::string k_ExemplarRDF = "RDF";
const std::string k_ExemplarMinMaxDistances = "RDFMaxMinDistances";
const std::string k_GeneratedClusteringList = "NX_ClusteringList";
const std::string k_GeneratedRDF = "NX_RDF";
const std::string k_GeneratedMinMaxDistances = "NX_RDFMaxMinDistances";
Arguments CreateBinCountClusteringFixture(DataStructure& dataStructure, int32 numberOfBins)
{
  auto* imageGeomPtr = ImageGeom::Create(dataStructure, "BinCountGeometry");
  REQUIRE(imageGeomPtr != nullptr);
  imageGeomPtr->setDimensions({4, 4, 4});
  REQUIRE(imageGeomPtr->setSpacing({1, 1, 1}).valid());
  REQUIRE(imageGeomPtr->setOrigin({0, 0, 0}).valid());
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", TupleShapeType({4}), imageGeomPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* ensemblesPtr = AttributeMatrix::Create(dataStructure, "Ensembles", TupleShapeType({2}), imageGeomPtr->getId());
  REQUIRE(ensemblesPtr != nullptr);
  const DataPath featuresPath({"BinCountGeometry", "Features"});
  auto phasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, featuresPath.createChildPath("Phases"), {4}, {1});
  auto* phasesPtr = Int32ArrayType::Create(dataStructure, "Phases", std::move(phasesStore), featuresPtr->getId());
  REQUIRE(phasesPtr != nullptr);
  const std::array<int32, 4> phases = {0, 1, 1, 1};
  for(usize index = 0; index < phases.size(); index++)
  {
    (*phasesPtr)[index] = phases[index];
  }
  auto centroidsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, featuresPath.createChildPath("Centroids"), {4}, {3});
  auto* centroidsPtr = Float32ArrayType::Create(dataStructure, "Centroids", std::move(centroidsStore), featuresPtr->getId());
  REQUIRE(centroidsPtr != nullptr);
  const std::array<float32, 12> centroids = {0, 0, 0, 0, 0, 0, 1, 0, 0, 3, 0, 0};
  for(usize index = 0; index < centroids.size(); index++)
  {
    (*centroidsPtr)[index] = centroids[index];
  }
  auto biasedStore = data_store_utilities::CreateDataStore<bool>(dataStructure, featuresPath.createChildPath("Biased"), {4}, {1});
  auto* biasedPtr = BoolArrayType::Create(dataStructure, "Biased", std::move(biasedStore), featuresPtr->getId());
  REQUIRE(biasedPtr != nullptr);
  biasedPtr->fill(false);
  Arguments args;
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"BinCountGeometry"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_NumberOfBins_Key, std::make_any<int32>(numberOfBins));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_PhaseNumber_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SetRandomSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(featuresPath.createChildPath("Phases")));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(featuresPath.createChildPath("Centroids")));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"BinCountGeometry", "Ensembles"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_BiasedFeaturesArrayPath_Key, std::make_any<DataPath>(featuresPath.createChildPath("Biased")));
  return args;
}

/**
 * @brief Executes the filter on a phase whose pair distances cannot be binned and checks the undefined RDF.
 *
 * Requires a valid result, a NaN in every RDF bin of phase 1, and untouched RDF bins and distances for phase 0.
 */
void CheckUndefinedRdf(DataStructure& dataStructure, const Arguments& args, usize numberOfBins)
{
  const auto result = ComputeFeatureClusteringFilter{}.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);

  const DataPath ensembles({"BinCountGeometry", "Ensembles"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDF")));
  const auto& rdf = dataStructure.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDF"));
  REQUIRE(RequireTupleCount(rdf.getNumberOfTuples()) == 2);
  REQUIRE(rdf.getNumberOfComponents() == numberOfBins);
  for(usize bin = 0; bin < numberOfBins; bin++)
  {
    CHECK(rdf[bin] == 0.0F);
    CHECK(std::isnan(rdf[numberOfBins + bin]));
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDFMaxMinDistances")));
  const auto& maxMin = dataStructure.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDFMaxMinDistances"));
  REQUIRE(RequireTupleCount(maxMin.getNumberOfTuples()) == 2);
  REQUIRE(maxMin.getNumberOfComponents() == 2);
  CHECK(maxMin[0] == 0.0F);
  CHECK(maxMin[1] == 0.0F);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("SimplnxCore::ComputeFeatureClusteringFilter: Valid Filter Execution", "[SimplnxCore][ComputeFeatureClusteringFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_feature_clustering.tar.gz", "6_6_find_feature_clustering.dream3d");
  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_find_feature_clustering.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeFeatureClusteringFilter filter;
  Arguments args;

  // Create default Parameters for the filter.
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_NumberOfBins_Key, std::make_any<int32>(10));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_PhaseNumber_Key, std::make_any<int32>(2));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SetRandomSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_CellFeatureDataPath.createChildPath(k_Phases)));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(k_CellFeatureDataPath.createChildPath(k_Centroids)));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_BiasedFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(k_CellEnsembleAttributeMatrixPath));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_ClusteringListArrayName_Key, std::make_any<std::string>(k_GeneratedClusteringList));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RDFArrayName_Key, std::make_any<std::string>(k_GeneratedRDF));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_MaxMinArrayName_Key, std::make_any<std::string>(k_GeneratedMinMaxDistances));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  CompareNeighborLists<float32>(dataStructure, k_CellFeatureDataPath.createChildPath(k_ExemplarClusteringList), k_CellFeatureDataPath.createChildPath(k_GeneratedClusteringList));
  // The legacy RDF exemplar omits reference pairs involving sample zero (L11 / #1820).
  // Correct RDF normalization is checked by the independent closed-form test below.
  // The same seed gives the same samples, and the fix only adds reference pairs. So no bin can grow.
  // In this data set some of the 999 distances from sample zero fall inside the RDF distance range,
  // so at least one bin must shrink.
  {
    const auto& legacyRdf = dataStructure.getDataRefAs<Float32ArrayType>(k_CellEnsembleAttributeMatrixPath.createChildPath(k_ExemplarRDF));
    const auto& generatedRdf = dataStructure.getDataRefAs<Float32ArrayType>(k_CellEnsembleAttributeMatrixPath.createChildPath(k_GeneratedRDF));
    REQUIRE(generatedRdf.getSize() == legacyRdf.getSize());
    usize lowerBins = 0;
    for(usize i = 0; i < generatedRdf.getSize(); i++)
    {
      INFO(fmt::format("RDF index {}: generated {} legacy {}", i, generatedRdf[i], legacyRdf[i]));
      REQUIRE(generatedRdf[i] <= legacyRdf[i]);
      if(generatedRdf[i] < legacyRdf[i])
      {
        lowerBins++;
      }
    }
    REQUIRE(lowerBins > 0);
  }
  CompareArrays<float32>(dataStructure, k_CellEnsembleAttributeMatrixPath.createChildPath(k_ExemplarMinMaxDistances), k_CellEnsembleAttributeMatrixPath.createChildPath(k_GeneratedMinMaxDistances));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClusteringFilter: InValid Filter Execution", "[SimplnxCore][ComputeFeatureClusteringFilter]")
{
  unit_test::LoadPlugins();

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_find_feature_clustering.tar.gz", "6_6_find_feature_clustering.dream3d");

  // Read Exemplar DREAM3D File Filter
  auto exemplarFilePath = fs::path(fmt::format("{}/6_6_find_feature_clustering.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = LoadDataStructure(exemplarFilePath);

  // Instantiate the filter, a DataStructure object and an Arguments Object
  ComputeFeatureClusteringFilter filter;
  Arguments args;

  // Mismatching cell feature data tuples case :
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(k_DataContainerPath));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_NumberOfBins_Key, std::make_any<int32>(10));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_PhaseNumber_Key, std::make_any<int32>(2));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SetRandomSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(k_DataContainerPath.createChildPath(k_CellDataWithSpaces).createChildPath(k_Phases)));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(k_CellFeatureDataPath.createChildPath(k_Centroids)));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_BiasedFeaturesArrayPath_Key, std::make_any<DataPath>(DataPath{}));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(k_CellEnsembleAttributeMatrixPath));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_ClusteringListArrayName_Key, std::make_any<std::string>(k_GeneratedClusteringList));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RDFArrayName_Key, std::make_any<std::string>(k_GeneratedRDF));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_MaxMinArrayName_Key, std::make_any<std::string>(k_GeneratedMinMaxDistances));

  // Preflight the filter and check result
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions)

  // Execute the filter and check the result
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result)

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClusteringFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeFeatureClusteringFilter][BackwardsCompatibility]")
{
  const std::string version = GENERATE("6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeFeatureClusteringFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeFeatureClusteringFilter>::uuid);
  if(version == "6_5")
  {
    CHECK(args.value<bool>(ComputeFeatureClusteringFilter::k_SetRandomSeed_Key) == true);
    CHECK(args.value<uint64>(ComputeFeatureClusteringFilter::k_SeedValue_Key) == 5);
  }
  CHECK(args.value<int32>(ComputeFeatureClusteringFilter::k_NumberOfBins_Key) == 5);
  CHECK(args.value<int32>(ComputeFeatureClusteringFilter::k_PhaseNumber_Key) == 5);
  CHECK(args.value<bool>(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key) == true);
  CHECK(args.value<DataPath>(ComputeFeatureClusteringFilter::k_SelectedImageGeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeFeatureClusteringFilter::k_FeaturePhasesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeFeatureClusteringFilter::k_CentroidsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeFeatureClusteringFilter::k_BiasedFeaturesArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeFeatureClusteringFilter::k_CellEnsembleAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<std::string>(ComputeFeatureClusteringFilter::k_ClusteringListArrayName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeFeatureClusteringFilter::k_MaxMinArrayName_Key) == "TestName");
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: zero bins preflight", "[SimplnxCore][ComputeFeatureClustering]")
{
  DataStructure dataStructure;
  const Arguments args = CreateBinCountClusteringFixture(dataStructure, 0);
  const auto result = ComputeFeatureClusteringFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -54099);
  CHECK(result.output_actions.errors().front().message == "Number of Bins for RDF must be at least 1, but was 0.");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: four bins control", "[SimplnxCore][ComputeFeatureClustering]")
{
  DataStructure dataStructure;
  Arguments args = CreateBinCountClusteringFixture(dataStructure, 4);
  const bool removeBiasedFeatures = GENERATE(false, true);
  CAPTURE(removeBiasedFeatures);
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(removeBiasedFeatures));
  ComputeFeatureClusteringFilter filter;
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  const auto result = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath outputPath({"BinCountGeometry", "Ensembles"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(outputPath.createChildPath("RDF")));
  const auto& rdf = dataStructure.getDataRefAs<Float32ArrayType>(outputPath.createChildPath("RDF"));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(outputPath.createChildPath("RDFMaxMinDistances")));
  const auto& maxMin = dataStructure.getDataRefAs<Float32ArrayType>(outputPath.createChildPath("RDFMaxMinDistances"));
  REQUIRE(rdf.getSize() == 8);
  REQUIRE(maxMin.getSize() == 4);
  // Distances 1, 2, and 3 each occur twice. The last distance stays in the last bin.
  // Independent lattice-cell population enumeration gives these ordered reference-pair counts for seed 5489.
  // The enumeration includes all 999000 ordered pairs of the 1000 sample points, including pairs with sample 0.
  const std::array<float32, 4> referencePairs = {175500, 53124, 292846, 46806};
  const std::array<float32, 4> observedPairs = {2, 0, 2, 2};
  for(usize bin = 0; bin < 4; bin++)
  {
    CHECK(rdf[bin] == 0);
    CHECK(rdf[4 + bin] == observedPairs[bin] / ((referencePairs[bin] / 999000.0F) * 6.0F));
  }
  const std::array<float32, 4> expectedMaxMin = {0, 0, 3, 1};
  for(usize index = 0; index < expectedMaxMin.size(); index++)
  {
    CHECK(maxMin[index] == expectedMaxMin[index]);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: negative bins preflight", "[SimplnxCore][ComputeFeatureClustering]")
{
  DataStructure dataStructure;
  const Arguments args = CreateBinCountClusteringFixture(dataStructure, -1);
  const auto result = ComputeFeatureClusteringFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
  REQUIRE(result.output_actions.errors().size() == 1);
  CHECK(result.output_actions.errors().front().code == -54099);
  CHECK(result.output_actions.errors().front().message == "Number of Bins for RDF must be at least 1, but was -1.");
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: invalid bins execute leaves data unchanged", "[SimplnxCore][ComputeFeatureClustering]")
{
  const int32 numberOfBins = GENERATE(0, -1);
  CAPTURE(numberOfBins);
  DataStructure dataStructure;
  const Arguments args = CreateBinCountClusteringFixture(dataStructure, numberOfBins);
  const auto originalPaths = dataStructure.getAllDataPaths();
  const DataPath featuresPath({"BinCountGeometry", "Features"});
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(featuresPath.createChildPath("Phases")));
  const auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(featuresPath.createChildPath("Phases"));
  const std::vector<int32> originalPhases(phases.begin(), phases.end());
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(featuresPath.createChildPath("Centroids")));
  const auto& centroids = dataStructure.getDataRefAs<Float32ArrayType>(featuresPath.createChildPath("Centroids"));
  const std::vector<float32> originalCentroids(centroids.begin(), centroids.end());
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<BoolArrayType>(featuresPath.createChildPath("Biased")));
  const auto& biased = dataStructure.getDataRefAs<BoolArrayType>(featuresPath.createChildPath("Biased"));
  const std::vector<bool> originalBiased(biased.begin(), biased.end());
  IFilter::ExecuteResult result;
  REQUIRE_NOTHROW(result = ComputeFeatureClusteringFilter{}.execute(dataStructure, args));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE(result.result.errors().size() == 1);
  CHECK(result.result.errors().front().code == -54099);
  CHECK(result.result.errors().front().message == fmt::format("Number of Bins for RDF must be at least 1, but was {}.", numberOfBins));
  CHECK(dataStructure.getAllDataPaths() == originalPaths);
  CHECK(std::vector<int32>(phases.begin(), phases.end()) == originalPhases);
  CHECK(std::vector<float32>(centroids.begin(), centroids.end()) == originalCentroids);
  CHECK(std::vector<bool>(biased.begin(), biased.end()) == originalBiased);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: phase has no feature pairs", "[SimplnxCore][ComputeFeatureClustering]")
{
  DataStructure dataStructure;
  const Arguments args = CreateBinCountClusteringFixture(dataStructure, 4);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"BinCountGeometry", "Features", "Phases"})));
  auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"BinCountGeometry", "Features", "Phases"}));
  // Phase 1 keeps zero features or one feature, so it has no pair distance.
  phases[1] = GENERATE(0, 1);
  phases[2] = 0;
  phases[3] = 0;
  CheckUndefinedRdf(dataStructure, args, 4);

  const auto& maxMin = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"BinCountGeometry", "Ensembles", "RDFMaxMinDistances"}));
  CHECK(std::isnan(maxMin[2]));
  CHECK(std::isnan(maxMin[3]));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<float32>>(DataPath({"BinCountGeometry", "Features", "ClusteringList"})));
  const auto& clustering = dataStructure.getDataRefAs<NeighborList<float32>>(DataPath({"BinCountGeometry", "Features", "ClusteringList"}));
  REQUIRE(clustering.getNumberOfLists() == 4);
  for(int32 feature = 0; feature < 4; feature++)
  {
    CHECK(clustering.getListSize(feature) == 0);
  }
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: phase has one distinct pair distance", "[SimplnxCore][ComputeFeatureClustering]")
{
  DataStructure dataStructure;
  Arguments args = CreateBinCountClusteringFixture(dataStructure, 4);
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(GENERATE(false, true)));
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"BinCountGeometry", "Features", "Phases"})));
  auto& phases = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"BinCountGeometry", "Features", "Phases"}));
  // Phase 1 keeps features 1 and 2. Their centroids are (0, 0, 0) and (1, 0, 0), so the only pair distance is 1.
  phases[3] = 0;
  CheckUndefinedRdf(dataStructure, args, 4);

  const auto& maxMin = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"BinCountGeometry", "Ensembles", "RDFMaxMinDistances"}));
  CHECK(maxMin[2] == 1.0F);
  CHECK(maxMin[3] == 1.0F);
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<NeighborList<float32>>(DataPath({"BinCountGeometry", "Features", "ClusteringList"})));
  const auto& clustering = dataStructure.getDataRefAs<NeighborList<float32>>(DataPath({"BinCountGeometry", "Features", "ClusteringList"}));
  REQUIRE(clustering.getNumberOfLists() == 4);
  CHECK(clustering.getListSize(0) == 0);
  CHECK(clustering.getListSize(3) == 0);
  for(const int32 feature : {1, 2})
  {
    REQUIRE(clustering.getListSize(feature) == 1);
    bool ok = false;
    CHECK(clustering.getValue(feature, 0, ok) == 1.0F);
    CHECK(ok);
  }
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: RDF cache indices", "[SimplnxCore][ComputeFeatureClustering]")
{
  CHECK(ComputeFeatureClustering::RdfCacheIndex(2147483647, 3, 5) == uint64{6442450946});
  CHECK(ComputeFeatureClustering::RdfCacheIndex(1048576, 1048576, 7) == uint64{1099511627783});
  CHECK(ComputeFeatureClustering::RdfCacheIndex(4, 2, 3) == 11);
}

TEST_CASE("SimplnxCore::ComputeFeatureClustering: positive bin count domain", "[SimplnxCore][ComputeFeatureClustering]")
{
  const int32 numberOfBins = GENERATE(1, std::numeric_limits<int32>::max());
  DataStructure dataStructure;
  const Arguments args = CreateBinCountClusteringFixture(dataStructure, numberOfBins);
  const auto preflight = ComputeFeatureClusteringFilter{}.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClusteringFilter: Complete reference pair normalization", "[SimplnxCore][ComputeFeatureClusteringFilter]")
{
  DataStructure dataStructure;
  auto* geometryPtr = ImageGeom::Create(dataStructure, "Image");
  REQUIRE(geometryPtr != nullptr);
  geometryPtr->setDimensions({1, 1, 1});
  REQUIRE(geometryPtr->setSpacing({1.0f, 1.0f, 1.0f}).valid());
  auto* featuresPtr = AttributeMatrix::Create(dataStructure, "Features", TupleShapeType({4}), geometryPtr->getId());
  REQUIRE(featuresPtr != nullptr);
  auto* ensemblesPtr = AttributeMatrix::Create(dataStructure, "Ensembles", TupleShapeType({2}), geometryPtr->getId());
  REQUIRE(ensemblesPtr != nullptr);
  auto* phasesPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, "Phases", {4}, {1}, featuresPtr->getId());
  auto* centroidsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "Centroids", {4}, {3}, featuresPtr->getId());
  REQUIRE(phasesPtr != nullptr);
  REQUIRE(centroidsPtr != nullptr);
  phasesPtr->fill(1);
  (*phasesPtr)[0] = 0;
  centroidsPtr->fill(0.0f);
  (*centroidsPtr)[9] = 0.5f;

  ComputeFeatureClusteringFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SelectedImageGeometryPath_Key, std::make_any<DataPath>(DataPath({"Image"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_NumberOfBins_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_PhaseNumber_Key, std::make_any<int32>(1));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RemoveBiasedFeatures_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SetRandomSeed_Key, std::make_any<bool>(true));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_SeedValue_Key, std::make_any<uint64>(5489));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_FeaturePhasesArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Features", "Phases"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CentroidsArrayPath_Key, std::make_any<DataPath>(DataPath({"Image", "Features", "Centroids"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_CellEnsembleAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Image", "Ensembles"})));
  args.insertOrAssign(ComputeFeatureClusteringFilter::k_RDFArrayName_Key, std::make_any<std::string>("RDF"));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions)
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result)

  // Closed form: a one-voxel reference puts all 1000 * 999 ordered pairs at distance zero.
  // The three feature distances are 0, 0.5, 0.5. One bin contains all six ordered pairs.
  // Its reference probability is 1, so RDF = 6 / (1 * 3 * 2) = 1, independent of seed.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Ensembles", "RDF"})));
  const auto& rdf = dataStructure.getDataRefAs<Float32ArrayType>(DataPath({"Image", "Ensembles", "RDF"}));
  REQUIRE(rdf[1] == Approx(1.0f).margin(1.0e-6f));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureClusteringFilter: Nearly equal feature distances with ten million RDF bins", "[SimplnxCore][ComputeFeatureClusteringFilter]")
{
  DataStructure ds;
  constexpr int32 k_NumBins = 10'000'000;
  auto args = CreateBinCountClusteringFixture(ds, k_NumBins);
  auto& points = ds.getDataRefAs<Float32ArrayType>(DataPath({"BinCountGeometry", "Features", "Centroids"}));
  points[9] = 0.5F;
  points[10] = 0.866026F;

  ComputeFeatureClusteringFilter filter;
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  const DataPath ensembles({"BinCountGeometry", "Ensembles"});
  const auto& rdf = ds.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDF"));
  CHECK_FALSE(std::isnan(rdf[k_NumBins]));
  CHECK_FALSE(std::isnan(rdf[2 * k_NumBins - 1]));
  const auto& maxMin = ds.getDataRefAs<Float32ArrayType>(ensembles.createChildPath("RDFMaxMinDistances"));
  // Two sides have length 1.0000005 and one has length 1.
  CHECK(maxMin[2] == Approx(1.0000005).margin(2.0e-7));
  CHECK(maxMin[2] > maxMin[3]);
  CHECK(maxMin[3] == 1.0F);
}
