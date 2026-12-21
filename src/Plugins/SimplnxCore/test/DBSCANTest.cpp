#include "SimplnxCore/SimplnxCore_test_dirs.hpp"
#include <algorithm>
#include <catch2/catch.hpp>

#include "simplnx/Core/Application.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/DataIOCollection.hpp"
#include "simplnx/DataStructure/IO/Generic/IDataIOManager.hpp"
#include "simplnx/DataStructure/IO/Generic/IExternalSort.hpp"
#include "simplnx/DataStructure/IO/Generic/ITemporaryRecordStore.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataIOManager.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Parameters/ChoicesParameter.hpp"
#include "simplnx/Parameters/NumberBounds.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include "SimplnxCore/Filters/Algorithms/DBSCAN.hpp"
#include "SimplnxCore/Filters/Algorithms/DBSCANCommon.hpp"
#include "SimplnxCore/Filters/Algorithms/DBSCANScanline.hpp"
#include "SimplnxCore/Filters/DBSCANFilter.hpp"

#include <array>
#include <atomic>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
namespace fs = std::filesystem;

using namespace nx::core;

namespace
{
// 2D Cases - Derived From https://scikit-learn.org/stable/auto_examples/cluster/plot_cluster_comparison.html
const std::string k_AnisoArrayName = "aniso";
const DataPath k_AnisoArrayPath = DataPath({k_AnisoArrayName});
const std::string k_BlobsArrayName = "blobs";
const DataPath k_BlobsArrayPath = DataPath({k_BlobsArrayName});
const std::string k_CirclesArrayName = "noisy_circles";
const DataPath k_CirclesArrayPath = DataPath({k_CirclesArrayName});
const std::string k_MoonsArrayName = "noisy_moons";
const DataPath k_MoonsArrayPath = DataPath({k_MoonsArrayName});
const std::string k_NoStructureArrayName = "no_structure";
const DataPath k_NoStructureArrayPath = DataPath({k_NoStructureArrayName});
const std::string k_VariedArrayName = "varied";
const DataPath k_VariedArrayPath = DataPath({k_VariedArrayName});

const DataPath k_AnisoGeomPath = DataPath({"AnisoGeometry"});
const DataPath k_AnsioClusterArrayPath = k_AnisoGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("Aniso Cluster Ids");
const DataPath k_BlobsGeomPath = DataPath({"BlobsGeometry"});
const DataPath k_BlobsClusterArrayPath = k_BlobsGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("Blobs Cluster Ids");
const DataPath k_CirclesGeomPath = DataPath({"CirclesGeometry"});
const DataPath k_CirclesClusterArrayPath = k_CirclesGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("Circles Cluster Ids");
const DataPath k_MoonsGeomPath = DataPath({"MoonsGeometry"});
const DataPath k_MoonsClusterArrayPath = k_MoonsGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("Moons Cluster Ids");
const DataPath k_NoStructureGeomPath = DataPath({"NoStructureGeometry"});
const DataPath k_NoStructureClusterArrayPath = k_NoStructureGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("No Structure Cluster Ids");
const DataPath k_VariedGeomPath = DataPath({"VariedGeometry"});
const DataPath k_VariedClusterArrayPath = k_VariedGeomPath.createChildPath(constants::k_VertexDataWithSpaces).createChildPath("Varied Cluster Ids");

const std::string k_IdsPostFix = " Ids";
const std::string k_AMPostFix = " AM";

const fs::path k_2DTestFile(fmt::format("{}/dbscan_test/7_0_2d_dbscan_test_data.dream3d", unit_test::k_TestFilesDir));

void CheckClusterInvariants(const DataStructure& dataStructure, const DataPath& idsPath, const DataPath& amPath)
{
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(idsPath));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(idsPath);

  // Invariant 1: all IDs non-negative (0 = noise, >=1 = cluster label)
  for(int32 id : ids)
  {
    REQUIRE(id >= 0);
  }

  // Invariant 2: IDs are contiguous — no gap between 0 and maxId
  const int32 maxId = *std::ranges::max_element(ids);
  std::vector<bool> seen(static_cast<usize>(maxId + 1), false);
  for(const int32 id : ids)
  {
    seen[static_cast<usize>(id)] = true;
  }
  // Ignore ID zero because that's reserved for unlabeled points
  for(int32 i = 1; i <= maxId; i++)
  {
    REQUIRE(seen[static_cast<usize>(i)]);
  }

  // Invariant 3: AM tuple count equals maxId + 1
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(amPath));
  REQUIRE(static_cast<usize>(maxId + 1) == RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(amPath).getNumberOfTuples()));
}

void LDFTestCase2D(const DataPath& targetPath, float32 epsilonVal, int32 minPtsVal, const DataPath& exemplarClusterIds)
{
  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "dbscan_test.tar.gz", "dbscan_test");
  DataStructure dataStructure = unit_test::LoadDataStructure(k_2DTestFile);

  const std::string generatedIdsName = targetPath.getTargetName() + k_IdsPostFix;
  const auto generatedIdsPath = DataPath{{generatedIdsName}};
  const auto generatedAMPath = DataPath{{targetPath.getTargetName() + k_AMPostFix}};

  {
    // Configure the filter arguments.
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(epsilonVal));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(minPtsVal));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(targetPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(generatedIdsName));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(generatedAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/7_0_DBSCAN_LDF_2d_{}_test.dream3d", unit_test::k_BinaryTestOutputDir, targetPath.getTargetName())));
#endif

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath));
  const auto& generatedIds = dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath);
  const int32 maxVal = *std::ranges::max_element(generatedIds) + 1;

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath));
  REQUIRE(maxVal == RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath).getNumberOfTuples()));

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds));
  unit_test::CompareDataArrays<int32>(dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath), dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds));

  ::CheckClusterInvariants(dataStructure, generatedIdsPath, generatedAMPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

std::vector<usize> BinPoints(const Int32ArrayType& dataArray)
{
  const int32 maxVal = *std::ranges::max_element(dataArray);
  std::vector<usize> bins(maxVal + 1, 0);

  for(const int32 val : dataArray)
  {
    bins[val]++;
  }

  return bins;
}

void RandomTestCase2D(const DataPath& targetPath, float32 epsilonVal, int32 minPtsVal, const DataPath& exemplarClusterIds, ChoicesParameter::ValueType randomType)
{
  REQUIRE((randomType == to_underlying(DBSCAN::ParseOrder::Random) || randomType == to_underlying(DBSCAN::ParseOrder::SeededRandom)));

  const unit_test::TestFileSentinel testDataSentinel(unit_test::k_TestFilesDir, "dbscan_test.tar.gz", "dbscan_test");
  DataStructure dataStructure = unit_test::LoadDataStructure(k_2DTestFile);

  const std::string generatedIdsName = targetPath.getTargetName() + k_IdsPostFix;
  const auto generatedIdsPath = DataPath{{generatedIdsName}};
  const auto generatedAMPath = DataPath{{targetPath.getTargetName() + k_AMPostFix}};

  uint64 seed = std::mt19937_64::default_seed;

  {
    // Configure the filter arguments.
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(randomType));
    args.insertOrAssign(DBSCANFilter::k_SeedValue_Key, std::make_any<uint64>(seed)); // Will be ignored if randomType == DBSCAN::ParseOrder::Random
    args.insertOrAssign(DBSCANFilter::k_SeedArrayName_Key, std::make_any<std::string>("seed_array"));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(epsilonVal));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(minPtsVal));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(targetPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(generatedIdsName));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(generatedAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = filter.execute(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/7_0_DBSCAN_Random_2d_{}_test.dream3d", unit_test::k_BinaryTestOutputDir, targetPath.getTargetName())));
#endif

  // ParseOrder::Random draws a time-based seed inside the filter, so the shuffle differs on every
  // run. Report the seed the run actually used; without it a failure below is not reproducible.
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<UInt64ArrayType>(DataPath{{"seed_array"}}));
  const uint64 usedSeed = dataStructure.getDataRefAs<UInt64ArrayType>(DataPath{{"seed_array"}})[0];
  INFO(fmt::format("Parse order {} ran with seed {}", randomType, usedSeed));
  if(randomType == to_underlying(DBSCAN::ParseOrder::SeededRandom))
  {
    // SeededRandom must round-trip the user-supplied seed unchanged
    REQUIRE(usedSeed == seed);
  }

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath));
  const auto& generatedIds = dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath);
  std::vector<usize> generatedBins = ::BinPoints(generatedIds);
  REQUIRE_FALSE(generatedBins.empty());

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath));
  REQUIRE(generatedBins.size() == RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath).getNumberOfTuples()));

  // SeededRandom is deterministic so its output can be compared against the LDF exemplar.
  // Random uses a time-based seed: border-grid assignment is order-dependent, so cluster sizes
  // may differ from the exemplar across runs. Only structural invariants are checked for that case.
  if(randomType == to_underlying(DBSCAN::ParseOrder::SeededRandom))
  {
    REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds));
    const auto& exemplarIds = dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds);
    std::vector<usize> exemplarBins = ::BinPoints(exemplarIds);
    REQUIRE_FALSE(exemplarBins.empty());

    REQUIRE(generatedBins.size() == exemplarBins.size());

    // Identifier 0 is unlabeled points so these should match regardless
    REQUIRE(generatedBins[0] == exemplarBins[0]);

    // Clusters should be the same but id labels may be different
    std::vector<bool> visited(exemplarBins.size(), false);
    for(usize i = 1; i < generatedBins.size(); i++)
    {
      bool found = false;
      for(usize j = 1; j < exemplarBins.size(); j++)
      {
        if(!visited[j])
        {
          if(generatedBins[i] == exemplarBins[j])
          {
            found = true;
            visited[j] = true;
            break;
          }
        }
      }
      REQUIRE(found);
    }
  }

  ::CheckClusterInvariants(dataStructure, generatedIdsPath, generatedAMPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

/**
 * @brief Keeps its values in memory but reports out-of-core residency.
 *
 * DBSCANScanline selects its external implementation from the reported store
 * type, so this store reaches that implementation in a build without an
 * out-of-core storage plugin.
 * @tparam T Element type.
 */
template <typename T>
class ReportedOutOfCoreDataStore : public DataStore<T>
{
public:
  using DataStore<T>::DataStore;

  IDataStore::StoreType getStoreType() const override
  {
    return IDataStore::StoreType::OutOfCore;
  }
};

/**
 * @brief The built-in HDF5 manager, plus external-sort and temporary-record-store providers that fail when used.
 *
 * DBSCAN's external implementation requires both capabilities before it validates
 * input shapes. Its shape checks run before it creates a sorter or record store,
 * so k_ProviderReachedCode shows that execution passed every shape check.
 *
 * The manager keeps the "HDF5" format name and factories so it can stand in for
 * the built-in manager (see ScopedIOManagerReplacement). DataIOCollection asks
 * its managers in name order, and "HDF5" sorts before the out-of-core manager
 * "HDF5-OOC", so these providers answer in both in-core and out-of-core builds.
 */
class DBSCANShapeGuardHDF5Manager : public hdf5::DataIOManager
{
public:
  static constexpr int32 k_ProviderReachedCode = -54199;

  bool supportsExternalSort() const override
  {
    return true;
  }

  Result<std::unique_ptr<IExternalSort>> createExternalSort(const ExternalSortConfig& /*config*/) const override
  {
    return MakeErrorResult<std::unique_ptr<IExternalSort>>(k_ProviderReachedCode, "DBSCAN shape-guard test: execution reached external-sort creation.");
  }

  bool supportsTemporaryRecordStore() const override
  {
    return true;
  }

  Result<std::unique_ptr<ITemporaryRecordStore>> createTemporaryRecordStore(const TemporaryRecordStoreConfig& /*config*/) const override
  {
    return MakeErrorResult<std::unique_ptr<ITemporaryRecordStore>>(k_ProviderReachedCode, "DBSCAN shape-guard test: execution reached temporary record-store creation.");
  }
};

/**
 * @brief Replaces one registered I/O manager for the lifetime of this object.
 *
 * DataIOCollection cannot remove a manager, so the replacement takes the format
 * name of an existing manager and the destructor registers the saved original
 * again. The destructor also runs when a failed assertion unwinds the test, so
 * afterwards the collection holds exactly the managers it held before.
 */
class ScopedIOManagerReplacement
{
public:
  /**
   * @brief Registers replacement in place of the manager with the same format name.
   * @param collection Collection to change; it must outlive this object.
   * @param replacement Manager to register. Nothing is registered when no manager has its format name.
   */
  ScopedIOManagerReplacement(DataIOCollection& collection, const std::shared_ptr<IDataIOManager>& replacement)
  : m_Collection(collection)
  , m_Original(collection.getManager(replacement->formatName()))
  {
    // Registering under a new name would add a manager that nothing can remove.
    if(m_Original != nullptr)
    {
      m_Replaced = m_Collection.addIOManager(replacement).valid();
    }
  }

  ~ScopedIOManagerReplacement() noexcept
  {
    if(m_Replaced)
    {
      // A destructor cannot report failure; re-registering an accepted name succeeds.
      (void)m_Collection.addIOManager(m_Original);
    }
  }

  ScopedIOManagerReplacement(const ScopedIOManagerReplacement&) = delete;
  ScopedIOManagerReplacement(ScopedIOManagerReplacement&&) noexcept = delete;
  ScopedIOManagerReplacement& operator=(const ScopedIOManagerReplacement&) = delete;
  ScopedIOManagerReplacement& operator=(ScopedIOManagerReplacement&&) noexcept = delete;

  /**
   * @brief Reports whether the replacement is registered.
   * @return True when the original manager was found and replaced.
   */
  bool replaced() const noexcept
  {
    return m_Replaced;
  }

private:
  DataIOCollection& m_Collection;
  std::shared_ptr<IDataIOManager> m_Original;
  bool m_Replaced = false;
};

/**
 * @brief Calls DBSCANScanline directly, without the filter or its preflight, on out-of-core coordinates.
 * @param pointComponents Coordinate component count.
 * @param maskShape Mask tuple and component counts, or std::nullopt to run without a mask.
 * @return The algorithm result.
 */
Result<> RunDirectOutOfCoreScanline(usize pointComponents, std::optional<std::pair<usize, usize>> maskShape)
{
  constexpr usize k_PointTuples = 4;
  const DataPath pointsPath({"Points"});
  const DataPath maskPath({"Mask"});
  const DataPath idsPath({"Ids"});

  DataStructure dataStructure;
  auto pointStore = std::make_shared<ReportedOutOfCoreDataStore<float32>>(ShapeType{k_PointTuples}, ShapeType{pointComponents}, 0.0F);
  for(usize index = 0; index < pointStore->getSize(); ++index)
  {
    pointStore->setValue(index, static_cast<float32>(index) * 0.25F);
  }
  auto* pointsPtr = Float32ArrayType::Create(dataStructure, pointsPath.getTargetName(), pointStore);
  REQUIRE(pointsPtr != nullptr);
  // The external implementation runs only for out-of-core arrays.
  REQUIRE(IsOutOfCore(*pointsPtr));
  auto* idsPtr = Int32ArrayType::CreateWithStore<DataStore<int32>>(dataStructure, idsPath.getTargetName(), ShapeType{k_PointTuples}, ShapeType{1});
  REQUIRE(idsPtr != nullptr);
  if(maskShape.has_value())
  {
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, maskPath.getTargetName(), ShapeType{maskShape->first}, ShapeType{maskShape->second});
    REQUIRE(maskPtr != nullptr);
    maskPtr->fill(1);
  }

  DBSCANInputValues inputValues;
  inputValues.clustering_array_path = pointsPath;
  inputValues.mask_array_path = maskPath;
  inputValues.use_mask = maskShape.has_value();
  inputValues.feature_ids_array_path = idsPath;
  inputValues.epsilon = 1.0F;
  inputValues.min_points = 2;
  inputValues.distance_metric = cluster_utilities::DistanceMetric::Euclidean;
  inputValues.feature_am = DataPath({"Features"});
  inputValues.parse_order = to_underlying(DBSCAN::ParseOrder::LowDensityFirst);
  inputValues.seed = 5489;

  const std::atomic_bool shouldCancel = false;
  DBSCANScanline algorithm(dataStructure, IFilter::MessageHandler{}, shouldCancel, &inputValues);
  return algorithm();
}
} // namespace

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: Aniso", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.15f;
  int32 minPtsVal = 4;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_AnisoArrayPath, epsVal, minPtsVal, k_AnsioClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_AnisoArrayPath, epsVal, minPtsVal, k_AnsioClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_AnisoArrayPath, epsVal, minPtsVal, k_AnsioClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: Blobs", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.3f;
  int32 minPtsVal = 3;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_BlobsArrayPath, epsVal, minPtsVal, k_BlobsClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_BlobsArrayPath, epsVal, minPtsVal, k_BlobsClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_BlobsArrayPath, epsVal, minPtsVal, k_BlobsClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: Noisy Circles", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.3f;
  int32 minPtsVal = 3;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_CirclesArrayPath, epsVal, minPtsVal, k_CirclesClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_CirclesArrayPath, epsVal, minPtsVal, k_CirclesClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_CirclesArrayPath, epsVal, minPtsVal, k_CirclesClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: Noisy Moons", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.3f;
  int32 minPtsVal = 3;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_MoonsArrayPath, epsVal, minPtsVal, k_MoonsClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_MoonsArrayPath, epsVal, minPtsVal, k_MoonsClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_MoonsArrayPath, epsVal, minPtsVal, k_MoonsClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: No Structure", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.3f;
  int32 minPtsVal = 3;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_NoStructureArrayPath, epsVal, minPtsVal, k_NoStructureClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_NoStructureArrayPath, epsVal, minPtsVal, k_NoStructureClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_NoStructureArrayPath, epsVal, minPtsVal, k_NoStructureClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 2D Test: Varied", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  float32 epsVal = 0.18f;
  int32 minPtsVal = 3;
  // The exemplars were generated with LDF
  scope.execute([&] { ::LDFTestCase2D(k_VariedArrayPath, epsVal, minPtsVal, k_VariedClusterArrayPath); });
  scope.execute([&] { ::RandomTestCase2D(k_VariedArrayPath, epsVal, minPtsVal, k_VariedClusterArrayPath, DBSCAN::ParseOrder::Random); });
  scope.execute([&] { ::RandomTestCase2D(k_VariedArrayPath, epsVal, minPtsVal, k_VariedClusterArrayPath, DBSCAN::ParseOrder::SeededRandom); });
}

TEST_CASE("SimplnxCore::DBSCAN: 3D Test (LowDensityFirst)", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "dbscan_test.tar.gz", "dbscan_test");
  DataStructure dataStructure = unit_test::LoadDataStructure(fs::path(fmt::format("{}/dbscan_test/7_0_3d_dbscan_test_data.dream3d", unit_test::k_TestFilesDir)));

  const auto vertexGeom = DataPath{{"Reduced Vertex Geom"}};
  const DataPath targetPath = vertexGeom.createChildPath("Shared Vertex List");
  const DataPath exemplarClusterIds = vertexGeom.createChildPath("VertexData").createChildPath("Cluster Ids");

  const std::string generatedIdsName = targetPath.getTargetName() + k_IdsPostFix;
  const DataPath generatedIdsPath = vertexGeom.createChildPath(generatedIdsName);
  const DataPath generatedAMPath = vertexGeom.createChildPath(targetPath.getTargetName() + k_AMPostFix);

  {
    // Configure the filter arguments.
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(0.0099999998f));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(5));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(targetPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(generatedIdsName));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(generatedAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // The optional output supports manual inspection.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/7_0_DBSCAN_LDF_3d_test.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath));
  const auto& generatedIds = dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath);
  int32 maxVal = *std::ranges::max_element(generatedIds) + 1;

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath));
  REQUIRE(maxVal == RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(generatedAMPath).getNumberOfTuples()));

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds));
  unit_test::CompareDataArrays<int32>(dataStructure.getDataRefAs<Int32ArrayType>(generatedIdsPath), dataStructure.getDataRefAs<Int32ArrayType>(exemplarClusterIds));

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: Analytical Fixture F1 - No Clusters Warning", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Class 1 oracle: 4 points at unit-square corners, epsilon=0.1, minPoints=5.
  // Cell side = 0.1/sqrt(2) ~= 0.0707 -> each point occupies its own 1-point cell -> no core grids -> warning -85640.
  // Expected: all cluster IDs = 0, AM has 1 tuple.
  DataStructure dataStructure;

  const DataPath pointsPath{{"points"}};
  const DataPath clusterIdsPath{{"cluster_ids"}};
  const DataPath featureAMPath{{"cluster_am"}};

  auto* pointsArrPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "points", {4}, {2});
  REQUIRE(pointsArrPtr != nullptr);
  auto& pointsRef = pointsArrPtr->getDataStoreRef();
  pointsRef[0] = 0.0f;
  pointsRef[1] = 0.0f; // P0 = (0, 0)
  pointsRef[2] = 1.0f;
  pointsRef[3] = 0.0f; // P1 = (1, 0)
  pointsRef[4] = 0.0f;
  pointsRef[5] = 1.0f; // P2 = (0, 1)
  pointsRef[6] = 1.0f;
  pointsRef[7] = 1.0f; // P3 = (1, 1)

  {
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(0.1f));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(5));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(pointsPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("cluster_ids"));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(featureAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    DataStructure preview(dataStructure);
    const auto applied = preflightResult.output_actions.value().applyAll(preview, IDataAction::Mode::Preflight);
    SIMPLNX_RESULT_REQUIRE_VALID(applied);
    CHECK_FALSE(unit_test::GetRequiredData<AttributeMatrix>(preview, featureAMPath).getNumberOfTuples().has_value());
    CHECK(RequireTupleCount(unit_test::GetRequiredData<Int32ArrayType>(preview, clusterIdsPath).getNumberOfTuples()) == 4);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    // No core grids -> warning, not error
    REQUIRE(executeResult.result.valid());
    REQUIRE_FALSE(executeResult.result.warnings().empty());
    REQUIRE(executeResult.result.warnings()[0].code == -85640);
  }

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath));
  const auto& clusterIds = dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath);
  for(int32 id : clusterIds)
  {
    REQUIRE(id == 0);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath));
  REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath).getNumberOfTuples()) == 1);

  ::CheckClusterInvariants(dataStructure, clusterIdsPath, featureAMPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: Analytical Fixture F2 - Mask Exclusion", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Class 1 oracle: 3 points, P2 masked out.
  // epsilon=1.0, minPoints=2 -> cell side = 1.0/sqrt(2) ~= 0.707.
  // Active points P0=(0.0, 0.0) and P1=(0.1, 0.0) both land in grid cell 0 -> 2 points >= minPoints -> core grid -> Cluster 1.
  // P2=(0.0, 0.1) is masked -> excluded from binning -> stays cluster ID 0.
  // Expected: cluster_ids = [1, 1, 0], AM has 2 tuples.
  DataStructure dataStructure;

  const DataPath pointsPath{{"points"}};
  const DataPath maskPath{{"mask"}};
  const DataPath clusterIdsPath{{"cluster_ids"}};
  const DataPath featureAMPath{{"cluster_am"}};

  auto* pointsArrPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "points", {3}, {2});
  REQUIRE(pointsArrPtr != nullptr);
  auto& pointsRef = pointsArrPtr->getDataStoreRef();
  pointsRef[0] = 0.0f;
  pointsRef[1] = 0.0f; // P0 = (0.0, 0.0) included
  pointsRef[2] = 0.1f;
  pointsRef[3] = 0.0f; // P1 = (0.1, 0.0) included
  pointsRef[4] = 0.0f;
  pointsRef[5] = 0.1f; // P2 = (0.0, 0.1) masked out

  auto* maskArrPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "mask", {3}, {1});
  REQUIRE(maskArrPtr != nullptr);
  auto& maskRef = maskArrPtr->getDataStoreRef();
  maskRef[0] = 1; // P0 included
  maskRef[1] = 1; // P1 included
  maskRef[2] = 0; // P2 excluded

  {
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(2));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(pointsPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("cluster_ids"));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(featureAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath));
  const auto& clusterIds = dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath);
  REQUIRE(clusterIds[0] == 1); // P0 -> Cluster 1
  REQUIRE(clusterIds[1] == 1); // P1 -> Cluster 1
  REQUIRE(clusterIds[2] == 0); // P2 masked -> noise
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath));
  REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath).getNumberOfTuples()) == 2);

  ::CheckClusterInvariants(dataStructure, clusterIdsPath, featureAMPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: Analytical Fixture F3 - All Points Masked", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // Class 1 oracle: same 3 points as F2, but every point is masked off.
  // With no active point there are no grid bounds to derive, so no grid cell can be occupied and no
  // core grid can exist. This pins the contract for that case; before the bounds guard was added,
  // the grid dimensions were computed by casting NaN to usize, which is undefined behavior.
  // Expected: warning -85640, all cluster IDs = 0, AM has 1 tuple.
  DataStructure dataStructure;

  const DataPath pointsPath{{"points"}};
  const DataPath maskPath{{"mask"}};
  const DataPath clusterIdsPath{{"cluster_ids"}};
  const DataPath featureAMPath{{"cluster_am"}};

  auto* pointsArrPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "points", {3}, {2});
  REQUIRE(pointsArrPtr != nullptr);
  auto& pointsRef = pointsArrPtr->getDataStoreRef();
  pointsRef[0] = 0.0f;
  pointsRef[1] = 0.0f; // P0 = (0.0, 0.0)
  pointsRef[2] = 0.1f;
  pointsRef[3] = 0.0f; // P1 = (0.1, 0.0)
  pointsRef[4] = 0.0f;
  pointsRef[5] = 0.1f; // P2 = (0.0, 0.1)

  auto* maskArrPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "mask", {3}, {1});
  REQUIRE(maskArrPtr != nullptr);
  auto& maskRef = maskArrPtr->getDataStoreRef();
  maskRef[0] = 0;
  maskRef[1] = 0;
  maskRef[2] = 0;

  {
    DBSCANFilter filter;
    Arguments args;

    args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(1.0f));
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(2));
    args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
    args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
    args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(pointsPath));
    args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("cluster_ids"));
    args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(featureAMPath));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    // Nothing to cluster -> warning, not error and not a crash
    REQUIRE(executeResult.result.valid());
    REQUIRE_FALSE(executeResult.result.warnings().empty());
    REQUIRE(executeResult.result.warnings()[0].code == -85640);
  }

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath));
  const auto& clusterIds = dataStructure.getDataRefAs<Int32ArrayType>(clusterIdsPath);
  for(int32 id : clusterIds)
  {
    REQUIRE(id == 0);
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath));
  REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(featureAMPath).getNumberOfTuples()) == 1);

  ::CheckClusterInvariants(dataStructure, clusterIdsPath, featureAMPath);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: genuine HDF5 65536-batch tail oracle", "[SimplnxCore][DBSCAN][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  constexpr usize k_BatchTuples = 65536;
  constexpr usize k_PointTuples = k_BatchTuples + 2;
  DataStructure dataStructure;
  const DataPath pointsPath({"Boundary Points"});
  const DataPath maskPath({"Boundary Mask"});
  const DataPath idsPath({"Boundary ClusterIds"});
  const DataPath featurePath({"Boundary Clusters"});
  auto pointStore = data_store_utilities::CreateDataStore<float32>(dataStructure, pointsPath, {k_PointTuples}, {2});
  auto maskStore = data_store_utilities::CreateDataStore<uint8>(dataStructure, maskPath, {k_PointTuples}, {1});
  auto* pointsPtr = Float32ArrayType::Create(dataStructure, pointsPath.getTargetName(), pointStore);
  auto* maskPtr = UInt8ArrayType::Create(dataStructure, maskPath.getTargetName(), maskStore);
  REQUIRE(pointsPtr != nullptr);
  REQUIRE(maskPtr != nullptr);
  pointsPtr->fill(100.0F);
  maskPtr->fill(0);
  (*pointsPtr)[0] = 0.0F;
  (*pointsPtr)[1] = 0.0F;
  (*maskPtr)[0] = 1;

  // Four nearby points form two adjacent core grids with epsilon=1 and
  // minPoints=2. They form one cluster; the distant origin point is noise.
  const std::array<float32, 4> xValues = {10.0F, 10.125F, 10.75F, 10.875F};
  for(usize witnessIdx = 0; witnessIdx < xValues.size(); witnessIdx++)
  {
    const usize pointIdx = k_BatchTuples - 2 + witnessIdx;
    (*pointsPtr)[pointIdx * 2] = xValues[witnessIdx];
    (*pointsPtr)[pointIdx * 2 + 1] = 10.0F;
    (*maskPtr)[pointIdx] = 1;
  }
  REQUIRE(pointStore->getDataFormat() == "HDF5-OOC");
  REQUIRE(maskStore->getDataFormat() == "HDF5-OOC");

  DBSCANFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
  args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(1.0F));
  args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(2));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
  args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(maskPath));
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(pointsPath));
  args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(idsPath.getTargetName()));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(featurePath));
  const auto before = GetAlgorithmPathExecutionCounts();
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  const auto after = GetAlgorithmPathExecutionCounts();
  REQUIRE(after.out_of_core_on_out_of_core_store == before.out_of_core_on_out_of_core_store + 1);
  REQUIRE(after.in_core == before.in_core);
  REQUIRE(executeResult.result.warnings().empty());

  REQUIRE_NOTHROW(dataStructure.getDataRefAs<Int32ArrayType>(idsPath));
  const auto& ids = dataStructure.getDataRefAs<Int32ArrayType>(idsPath);
  REQUIRE(ids.getDataStoreRef().getDataFormat() == "HDF5-OOC");
  std::vector<int32> actual(k_PointTuples);
  auto readResult = ids.getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(readResult);
  for(usize pointIdx = 0; pointIdx < k_PointTuples; pointIdx++)
  {
    INFO("point " << pointIdx);
    REQUIRE(actual[pointIdx] == (pointIdx >= k_BatchTuples - 2 ? 1 : 0));
  }
  REQUIRE_NOTHROW(dataStructure.getDataRefAs<AttributeMatrix>(featurePath));
  REQUIRE(RequireTupleCount(dataStructure.getDataRefAs<AttributeMatrix>(featurePath).getNumberOfTuples()) == 2);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCANFilter: No-mask preflight does not create a cell-sized temporary mask", "[SimplnxCore][DBSCANFilter]")
{
  unit_test::LoadPlugins();
  DataStructure dataStructure;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Points", ShapeType{4}, ShapeType{2});
  REQUIRE(pointsPtr != nullptr);

  DBSCANFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
  args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(1.0F));
  args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(2));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Points"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("Ids"));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"Features"})));

  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  CHECK(preflightResult.output_actions.value().actions.size() == 2);
  CHECK(preflightResult.output_actions.value().deferred_actions.empty());
}

TEST_CASE("SimplnxCore::DBSCAN: Reject multi-component mask in preflight", "[SimplnxCore][DBSCAN][ComponentShape]")
{
  DataStructure dataStructure;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Points", ShapeType{4}, ShapeType{2});
  REQUIRE(pointsPtr != nullptr);
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", ShapeType{4}, ShapeType{2});
  REQUIRE(maskPtr != nullptr);

  DBSCANFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Points"})));
  args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"Features"})));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
  auto unmaskedResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(unmaskedResult.output_actions);

  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -208);
}

TEST_CASE("SimplnxCore::DBSCAN: Reject short mask in preflight", "[SimplnxCore][DBSCAN][ComponentShape]")
{
  DataStructure dataStructure;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Points", ShapeType{4}, ShapeType{2});
  REQUIRE(pointsPtr != nullptr);
  auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "Mask", ShapeType{3}, ShapeType{1});
  REQUIRE(maskPtr != nullptr);

  DBSCANFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Points"})));
  args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"Features"})));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
  auto unmaskedResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(unmaskedResult.output_actions);

  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
  auto preflightResult = filter.preflight(dataStructure, args);
  REQUIRE(preflightResult.output_actions.invalid());
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  REQUIRE(preflightResult.output_actions.errors()[0].code == -7587);
  const auto& message = preflightResult.output_actions.errors()[0].message;
  REQUIRE_THAT(message, Catch::Matchers::Contains("**Attribute Array to Cluster** 'Points' has 4 tuples"));
  REQUIRE_THAT(message, Catch::Matchers::Contains("**Cell Mask Array** 'Mask' has 3 tuples"));
}

TEST_CASE("SimplnxCore::DBSCAN: Reject StringArray mask before checking tuple counts", "[SimplnxCore][DBSCAN][ComponentShape]")
{
  DataStructure dataStructure;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "Points", ShapeType{4}, ShapeType{2});
  REQUIRE(pointsPtr != nullptr);
  auto* maskPtr = StringArray::CreateWithValues(dataStructure, "Mask", ShapeType{3}, {"1", "1", "1"});
  REQUIRE(maskPtr != nullptr);

  DBSCANFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"Points"})));
  args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(DataPath({"Mask"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"Features"})));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(true));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  const auto& error = preflightResult.output_actions.errors().front();
  CHECK(error.code == filter_parameter::constants::k_ValidateArrayTypeError);
  CHECK(error.message.find("'Mask' has kind StringArray") != std::string::npos);
}

TEST_CASE("SimplnxCore::DBSCANScanline: Direct out-of-core call rejects invalid input shapes", "[SimplnxCore][DBSCAN][ComponentShape]")
{
  DataIOCollection& collection = data_store_utilities::GetIOCollection();
  const std::shared_ptr<IDataIOManager> builtInHDF5Manager = collection.getManager("HDF5");
  REQUIRE(builtInHDF5Manager != nullptr);
  const bool hadExternalSort = collection.hasExternalSortCapability();
  const bool hadTemporaryRecordStore = collection.hasTemporaryRecordStoreCapability();

  {
    const ScopedIOManagerReplacement providers(collection, std::make_shared<DBSCANShapeGuardHDF5Manager>());
    REQUIRE(providers.replaced());

    SECTION("Valid shapes pass the shape checks")
    {
      const Result<> result = RunDirectOutOfCoreScanline(2, std::make_pair(usize{4}, usize{1}));
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == DBSCANShapeGuardHDF5Manager::k_ProviderReachedCode);
    }
    SECTION("Four coordinate components")
    {
      const Result<> result = RunDirectOutOfCoreScanline(4, std::nullopt);
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == -54060);
      REQUIRE_THAT(result.errors()[0].message, Catch::Matchers::Contains("has a component count of 4"));
    }
    SECTION("Two-component mask")
    {
      const Result<> result = RunDirectOutOfCoreScanline(2, std::make_pair(usize{4}, usize{2}));
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == -54062);
      REQUIRE_THAT(result.errors()[0].message, Catch::Matchers::Contains("it has 4 tuples and a component count of 2"));
    }
    SECTION("Short mask")
    {
      const Result<> result = RunDirectOutOfCoreScanline(2, std::make_pair(usize{3}, usize{1}));
      REQUIRE(result.invalid());
      REQUIRE(result.errors().size() == 1);
      REQUIRE(result.errors()[0].code == -54062);
      REQUIRE_THAT(result.errors()[0].message, Catch::Matchers::Contains("it has 3 tuples and a component count of 1"));
    }
  }

  SECTION("An exception inside the replacement scope restores the built-in manager")
  {
    // A failed REQUIRE also leaves the scope by throwing.
    const auto failInsideScope = [&collection]() {
      const ScopedIOManagerReplacement providers(collection, std::make_shared<DBSCANShapeGuardHDF5Manager>());
      if(providers.replaced())
      {
        throw std::runtime_error("Simulated assertion failure inside the replacement scope");
      }
    };
    REQUIRE_THROWS_AS(failInsideScope(), std::runtime_error);
  }

  // Later tests in the same process must see the collection as it was before this test.
  REQUIRE(collection.getManager("HDF5") == builtInHDF5Manager);
  REQUIRE(collection.hasExternalSortCapability() == hadExternalSort);
  REQUIRE(collection.hasTemporaryRecordStoreCapability() == hadTemporaryRecordStore);
}

TEST_CASE("SimplnxCore::DBSCANFilter: SIMPL Backwards Compatibility", "[SimplnxCore][DBSCANFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "DBSCANFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<DBSCANFilter>::uuid);
  CHECK(args.value<float32>(DBSCANFilter::k_Epsilon_Key) == 2.5F);
  CHECK(args.value<int32>(DBSCANFilter::k_MinPoints_Key) == 5);
  CHECK(args.value<ChoicesParameter::ValueType>(DBSCANFilter::k_DistanceMetric_Key) == 2);
  CHECK(args.value<bool>(DBSCANFilter::k_UseMask_Key));
  CHECK(args.value<DataPath>(DBSCANFilter::k_SelectedArrayPath_Key) == DataPath({"Scan", "Cells", "Measurements"}));
  CHECK(args.value<DataPath>(DBSCANFilter::k_MaskArrayPath_Key) == DataPath({"Scan", "Cells", "Included"}));
  CHECK(args.value<std::string>(DBSCANFilter::k_FeatureIdsArrayName_Key) == "PopulationIds");
  CHECK(args.value<DataPath>(DBSCANFilter::k_FeatureAMPath_Key) == DataPath({"Scan", "Populations"}));
}

TEST_CASE("SimplnxCore::DBSCAN: Reject invalid parameters in preflight", "[SimplnxCore][DBSCAN]")
{
  DataStructure dataStructure;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "points", {4}, {2});
  REQUIRE(pointsPtr != nullptr);
  pointsPtr->fill(0.0f);

  DBSCANFilter filter;
  Arguments args;
  args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(1.0f));
  args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(1));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"points"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("cluster_ids"));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"cluster_am"})));

  SECTION("Epsilon must be finite and positive")
  {
    const float32 epsilon = GENERATE(0.0f, -1.0f, std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity());
    CAPTURE(epsilon);
    args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(epsilon));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == (std::isfinite(epsilon) ? -7584 : k_NumberNotFinite));
  }
  SECTION("Minimum Points must be positive")
  {
    const int32 minPoints = GENERATE(0, -1);
    CAPTURE(minPoints);
    args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(minPoints));
    auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().size() == 1);
    REQUIRE(result.output_actions.errors()[0].code == -7585);
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

namespace
{
/**
 * @brief Creates a 2D or 3D float32 clustering array whose points are the corners of a cube from 0 to 1000.
 * @param dataStructure Receives the array "points".
 * @param dimensions Number of coordinate components (2 or 3).
 * @return The array.
 */
Float32ArrayType& CreateCornerPoints(DataStructure& dataStructure, usize dimensions)
{
  const usize pointCount = usize{1} << dimensions;
  auto* pointsPtr = Float32ArrayType::CreateWithStore<DataStore<float32>>(dataStructure, "points", {pointCount}, {dimensions});
  REQUIRE(pointsPtr != nullptr);
  for(usize pointIdx = 0; pointIdx < pointCount; pointIdx++)
  {
    for(usize axis = 0; axis < dimensions; axis++)
    {
      (*pointsPtr)[pointIdx * dimensions + axis] = ((pointIdx >> axis) & 1) != 0 ? 1000.0F : 0.0F;
    }
  }
  return *pointsPtr;
}

/**
 * @brief Creates DBSCAN arguments for the "points" array.
 * @param epsilon Epsilon value.
 * @param maskPath Mask array path, or nothing for no mask.
 * @return The arguments.
 */
Arguments CreateCornerPointsArgs(float32 epsilon, const std::optional<DataPath>& maskPath)
{
  Arguments args;
  args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
  args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(epsilon));
  args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(1));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(maskPath.has_value()));
  if(maskPath.has_value())
  {
    args.insertOrAssign(DBSCANFilter::k_MaskArrayPath_Key, std::make_any<DataPath>(*maskPath));
  }
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(DataPath({"points"})));
  args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>("cluster_ids"));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(DataPath({"cluster_am"})));
  return args;
}
} // namespace

TEST_CASE("SimplnxCore::DBSCAN: Reject a search grid too large to index", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  const usize dimensions = GENERATE(usize{2}, usize{3});
  CAPTURE(dimensions);

  // The points span 0 to 1000 on every axis, and every case passes preflight.
  // - Axis: with Epsilon 1e-30, one axis spans about 1e33 grid cells.
  // - Axis span overflow: with Epsilon 1e-36, the padded extent is finite, but
  //   its cell span is larger than the largest float32 value.
  // - Cell count: each axis fits (about 1e10 cells in 2D, 2e7 in 3D), but the
  //   cell count of the dense grid does not fit in usize.
  // - Byte count: the cell count fits in usize (about 3e18), but the bytes of
  //   one usize per cell do not.
  // - Float overflow: with the largest float32 Epsilon, the bounds padded by one
  //   grid cell leave the float32 range, so the axis span is infinite.
  enum class GridLimit
  {
    Axis,
    AxisSpanOverflow,
    CellCount,
    ByteCount,
    FloatOverflow
  };
  const GridLimit limit = GENERATE(GridLimit::Axis, GridLimit::AxisSpanOverflow, GridLimit::CellCount, GridLimit::ByteCount, GridLimit::FloatOverflow);
  CAPTURE(to_underlying(limit));
  float32 epsilon = 1.0e-30F;
  std::string expectedText = "Increase Epsilon";
  if(limit == GridLimit::AxisSpanOverflow)
  {
    epsilon = 1.0e-36F;
  }
  else if(limit == GridLimit::CellCount)
  {
    epsilon = dimensions == 2 ? 1.0e-7F : 1.0e-4F;
  }
  else if(limit == GridLimit::ByteCount)
  {
    epsilon = dimensions == 2 ? 8.0e-7F : 1.2e-3F;
  }
  else if(limit == GridLimit::FloatOverflow)
  {
    epsilon = std::numeric_limits<float32>::max();
    expectedText = "exceed the 32-bit floating-point range. Rescale the coordinates and Epsilon to smaller values.";
  }
  const int32 expectedCode = limit == GridLimit::CellCount || limit == GridLimit::ByteCount ? dbscan_common::k_GridCellCountTooLargeError : dbscan_common::k_GridAxisTooLargeError;

  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  CreateCornerPoints(dataStructure, dimensions);
  DBSCANFilter filter;
  auto executeResult = scope.executeFilter(filter, dataStructure, CreateCornerPointsArgs(epsilon, std::nullopt));
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == expectedCode);
  REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains("'points'"));
  REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains(expectedText));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: Reject a non-finite unmasked coordinate", "[SimplnxCore][DBSCAN]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  const usize dimensions = GENERATE(usize{2}, usize{3});
  CAPTURE(dimensions);
  const float32 badValue = GENERATE(std::numeric_limits<float32>::quiet_NaN(), std::numeric_limits<float32>::infinity());
  CAPTURE(badValue);

  unit_test::AlgorithmTestScope scope(scenario);
  DataStructure dataStructure;
  Float32ArrayType& points = CreateCornerPoints(dataStructure, dimensions);
  const usize pointCount = RequireTupleCount(points.getNumberOfTuples());
  DBSCANFilter filter;
  // The corners are 1000 apart, so Epsilon 100 keeps each one its own cluster
  // and the valid run's grid small (21 cells per axis in 3D).
  constexpr float32 k_Epsilon = 100.0F;

  SECTION("One unmasked value")
  {
    // Tuple 2, Y axis. The bounds scan ignores a NaN in min/max, so only the
    // coordinate check can stop it before binning.
    points[2 * dimensions + 1] = badValue;
    auto executeResult = scope.executeFilter(filter, dataStructure, CreateCornerPointsArgs(k_Epsilon, std::nullopt));
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().size() == 1);
    REQUIRE(executeResult.result.errors()[0].code == dbscan_common::k_NonFiniteCoordinateError);
    REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains("Tuple 2 of the clustering array 'points'"));
    REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains("on the Y axis"));
  }
  SECTION("Every value")
  {
    points.fill(badValue);
    auto executeResult = scope.executeFilter(filter, dataStructure, CreateCornerPointsArgs(k_Epsilon, std::nullopt));
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
    REQUIRE(executeResult.result.errors().size() == 1);
    REQUIRE(executeResult.result.errors()[0].code == dbscan_common::k_NonFiniteCoordinateError);
    REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains("Tuple 0 of the clustering array 'points'"));
  }
  SECTION("A masked value is ignored")
  {
    points[2 * dimensions + 1] = badValue;
    auto* maskPtr = UInt8ArrayType::CreateWithStore<DataStore<uint8>>(dataStructure, "mask", {pointCount}, {1});
    REQUIRE(maskPtr != nullptr);
    maskPtr->fill(1);
    (*maskPtr)[2] = 0;
    auto executeResult = scope.executeFilter(filter, dataStructure, CreateCornerPointsArgs(k_Epsilon, DataPath({"mask"})));
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
    // Each remaining corner is its own one-point cluster; the masked tuple keeps Feature Id 0.
    const auto& clusterIds = dataStructure.getDataRefAs<Int32ArrayType>(DataPath({"cluster_ids"}));
    REQUIRE(clusterIds[2] == 0);
    for(usize pointIdx = 0; pointIdx < pointCount; pointIdx++)
    {
      if(pointIdx != 2)
      {
        REQUIRE(clusterIds[pointIdx] > 0);
      }
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCAN: genuine HDF5 search grid and coordinate checks", "[SimplnxCore][DBSCAN][.OocStoreContract]")
{
  REQUIRE(Application::Instance()->getIOManager("HDF5-OOC") != nullptr);
  const unit_test::PreferencesSentinel preferencesSentinel(DataStorageMode::ForceOutOfCore, 1);
  // Axis: with Epsilon 1e-30, the X axis from 0 to 1000 spans about 1e33 grid cells.
  // NaN: the second point has a NaN X coordinate, which the bounds scan would otherwise ignore.
  const bool axisTooLarge = GENERATE(true, false);
  CAPTURE(axisTooLarge);
  DataStructure dataStructure;
  const DataPath pointsPath({"Wide Points"});
  const DataPath idsPath({"Wide ClusterIds"});
  const DataPath featurePath({"Wide Clusters"});
  auto pointStore = data_store_utilities::CreateDataStore<float32>(dataStructure, pointsPath, {2}, {2});
  auto* pointsPtr = Float32ArrayType::Create(dataStructure, pointsPath.getTargetName(), pointStore);
  REQUIRE(pointsPtr != nullptr);
  REQUIRE(pointStore->getDataFormat() == "HDF5-OOC");
  (*pointsPtr)[0] = 0.0F;
  (*pointsPtr)[1] = 0.0F;
  (*pointsPtr)[2] = axisTooLarge ? 1000.0F : std::numeric_limits<float32>::quiet_NaN();
  (*pointsPtr)[3] = 0.0F;

  DBSCANFilter filter;
  auto args = filter.getDefaultArguments();
  args.insertOrAssign(DBSCANFilter::k_ParseOrderIndex_Key, std::make_any<ChoicesParameter::ValueType>(to_underlying(DBSCAN::ParseOrder::LowDensityFirst)));
  args.insertOrAssign(DBSCANFilter::k_Epsilon_Key, std::make_any<float32>(axisTooLarge ? 1.0e-30F : 1.0F));
  args.insertOrAssign(DBSCANFilter::k_MinPoints_Key, std::make_any<int32>(1));
  args.insertOrAssign(DBSCANFilter::k_UseMask_Key, std::make_any<bool>(false));
  args.insertOrAssign(DBSCANFilter::k_SelectedArrayPath_Key, std::make_any<DataPath>(pointsPath));
  args.insertOrAssign(DBSCANFilter::k_FeatureIdsArrayName_Key, std::make_any<std::string>(idsPath.getTargetName()));
  args.insertOrAssign(DBSCANFilter::k_FeatureAMPath_Key, std::make_any<DataPath>(featurePath));
  const auto before = GetAlgorithmPathExecutionCounts();
  auto executeResult = filter.execute(dataStructure, args);
  const auto after = GetAlgorithmPathExecutionCounts();
  REQUIRE(after.out_of_core_on_out_of_core_store == before.out_of_core_on_out_of_core_store + 1);
  REQUIRE(after.in_core == before.in_core);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().size() == 1);
  REQUIRE(executeResult.result.errors()[0].code == (axisTooLarge ? dbscan_common::k_GridAxisTooLargeError : dbscan_common::k_NonFiniteCoordinateError));
  REQUIRE_THAT(executeResult.result.errors()[0].message, Catch::Matchers::Contains("'Wide Points'"));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::DBSCANFilter: Empty points", "[SimplnxCore][DBSCANFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  ForceOocAlgorithmGuard pathGuard(scenario == unit_test::AlgorithmTestScenario::OutOfCoreAlgorithmOnInMemoryStore);
  DataStructure ds;
  REQUIRE(Float32ArrayType::CreateWithStore<DataStore<float32>>(ds, "points", {0}, {2}) != nullptr);
  DBSCANFilter filter;
  auto args = CreateCornerPointsArgs(1.0F, std::nullopt);
  auto preflight = filter.preflight(ds, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  auto result = filter.execute(ds, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  CHECK(result.result.errors().front().code == -54094);
}
