#include "SimplnxCore/Filters/Algorithms/ComputeFeatureSizes.hpp"
#include "SimplnxCore/Filters/Algorithms/ComputeFeatureSizesScanline.hpp"
#include "SimplnxCore/Filters/ComputeFeatureSizesFilter.hpp"
#include "SimplnxCore/SimplnxCore_test_dirs.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/UnitTest/CellTupleCountTest.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <array>
#include <catch2/catch.hpp>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

using namespace nx::core;

namespace fs = std::filesystem;

/**
 * @namespace LegacyTest
 * @brief Provides array names from the Small IN100 exemplar.
 */
namespace legacy_test
{
const std::string k_Volumes("Volumes");
const std::string k_EquivalentDiameters("EquivalentDiameters");
} // namespace legacy_test

/**
 * @namespace Test
 * @brief Provides generated feature-size fixtures and analytical validators.
 */
namespace test
{
constexpr usize k_OutputBlockTuples = 262144;
constexpr usize k_MultiBlockFeatureCount = k_OutputBlockTuples + 3;
constexpr int32 k_BulkWriteError = -78232;

// These names and paths define the test geometry hierarchy.
const std::string k_ImageGeomName = "Image";
const DataPath k_ImageGeomPath = DataPath({k_ImageGeomName});

const std::string k_CellAMName = "CellData";
const DataPath k_CellAMPath = k_ImageGeomPath.createChildPath(k_CellAMName);
const std::string k_FeatureIdsName = "FeatureIds";
const DataPath k_FeatureIdsPath = k_CellAMPath.createChildPath(k_FeatureIdsName);

const std::string k_FeatureAMName = "FeatureData";
const DataPath k_FeatureAMPath = k_ImageGeomPath.createChildPath(k_FeatureAMName);

// These names and paths select generated output arrays.
const std::string k_NumElementsName = "NumElements";
const DataPath k_NumElementsPath = k_FeatureAMPath.createChildPath(k_NumElementsName);
const std::string k_VolumesName = "Volumes";
const DataPath k_VolumesPath = k_FeatureAMPath.createChildPath(k_VolumesName);
const std::string k_EquivalentDiametersName = "EquivalentDiameters";
const DataPath k_EquivalentDiametersPath = k_FeatureAMPath.createChildPath(k_EquivalentDiametersName);

/**
 * @var k_RelativeTolerance
 * @brief Relative tolerance for hand-derived float32 oracle values.
 *
 * The tolerance permits several float32 ULPs from platform and TBB reduction order.
 * A larger
 * difference indicates a deviation from the analytical result.
 */
constexpr float64 k_RelativeTolerance = 1.0e-6;

namespace
{
/**
 * @brief Gets a required object and reports access exceptions through Catch2.
 * @tparam T Specifies the required object type.
 * @param dataStructure Contains the object.
 * @param path
 * Identifies the object.
 * @return Reference to the required object.
 */
template <typename T>
T& GetRequiredDataRef(DataStructure& dataStructure, const DataPath& path)
{
  T* dataPtr = nullptr;
  REQUIRE_NOTHROW(dataPtr = &dataStructure.getDataRefAs<T>(path));
  REQUIRE(dataPtr != nullptr);
  return *dataPtr;
}

/**
 * @brief Gets a required const object and reports access exceptions through Catch2.
 * @tparam T Specifies the required object type.
 * @param dataStructure Contains the object.
 * @param path
 * Identifies the object.
 * @return Const reference to the required object.
 */
template <typename T>
const T& GetRequiredDataRef(const DataStructure& dataStructure, const DataPath& path)
{
  const T* dataPtr = nullptr;
  REQUIRE_NOTHROW(dataPtr = &dataStructure.getDataRefAs<T>(path));
  REQUIRE(dataPtr != nullptr);
  return *dataPtr;
}
} // namespace

/**
 * @enum FeatureOutputGeometry
 * @brief Selects an analytical geometry for scanline output tests.
 */
enum class FeatureOutputGeometry : uint8
{
  Image2D,
  Image3D,
  RectGrid
};

/**
 * @struct BulkWriteRecord
 * @brief Records one flat bulk-write range.
 */
struct BulkWriteRecord
{
  usize start = 0;
  usize count = 0;

  bool operator==(const BulkWriteRecord&) const = default;
};

/**
 * @class ObservedDataStore
 * @brief Records bulk writes and can reject scalar writes or one bulk write.
 * @tparam T Specifies the stored value type.
 */
template <typename T>
class ObservedDataStore : public DataStore<T>
{
public:
  using value_type = typename DataStore<T>::value_type;

  /**
   * @brief Creates a zero-initialized observed store.
   * @param tupleCount Number of scalar tuples.
   * @param rejectScalarWrites True to throw if the algorithm writes one value.
   */
  ObservedDataStore(usize tupleCount, bool rejectScalarWrites)
  : DataStore<T>({tupleCount}, {1}, std::optional<T>{T{}})
  , m_RejectScalarWrites(rejectScalarWrites)
  {
  }

  /**
   * @brief Records or rejects one scalar write.
   * @param index Flat value index.
   * @param value Value to store.
   */
  void setValue(usize index, value_type value) override
  {
    m_ScalarWriteCount++;
    if(m_RejectScalarWrites)
    {
      throw std::runtime_error("ComputeFeatureSizesScanline used a scalar output write.");
    }
    DataStore<T>::setValue(index, value);
  }

  /**
   * @brief Records one bulk write and applies the configured test behavior.
   * @param startIndex First flat value index.
   * @param buffer Values to store.
   * @return The configured error,
   * or the in-memory store result.
   */
  [[nodiscard]] Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    m_BulkWrites.push_back({startIndex, buffer.size()});
    if(m_WriteObserver)
    {
      m_WriteObserver(m_BulkWrites.size());
    }
    if(m_BulkWriteError.has_value() && m_BulkWrites.size() == m_FailingBulkWrite)
    {
      return MakeErrorResult(*m_BulkWriteError, "Injected feature output bulk-write failure.");
    }
    return DataStore<T>::copyFromBuffer(startIndex, buffer);
  }

  /**
   * @brief Selects one bulk write that returns an error.
   * @param callIndex One-based bulk-write call index.
   * @param errorCode Error code to return.
   */
  void failBulkWrite(usize callIndex, int32 errorCode)
  {
    m_FailingBulkWrite = callIndex;
    m_BulkWriteError = errorCode;
  }

  /**
   * @brief Sets a callback that runs after each bulk write is recorded.
   * @param observer Callback that receives the one-based call index.
   */
  void setWriteObserver(std::function<void(usize)> observer)
  {
    m_WriteObserver = std::move(observer);
  }

  usize getScalarWriteCount() const noexcept
  {
    return m_ScalarWriteCount;
  }

  const std::vector<BulkWriteRecord>& getBulkWrites() const noexcept
  {
    return m_BulkWrites;
  }

private:
  bool m_RejectScalarWrites = false;
  usize m_ScalarWriteCount = 0;
  usize m_FailingBulkWrite = 0;
  std::optional<int32> m_BulkWriteError;
  std::function<void(usize)> m_WriteObserver;
  std::vector<BulkWriteRecord> m_BulkWrites;
};

/**
 * @struct ObservedFeatureOutputs
 * @brief Owns the three observed feature-output stores.
 */
struct ObservedFeatureOutputs
{
  std::shared_ptr<ObservedDataStore<int32>> num_elements;
  std::shared_ptr<ObservedDataStore<float32>> volumes;
  std::shared_ptr<ObservedDataStore<float32>> equivalent_diameters;
};

/**
 * @class ActualOocExecutionScope
 * @brief Preserves automatic dispatch for actual OOC-store tests.
 *
 * The shared AlgorithmTestScope supports resident stores only in this branch.
 * This local
 * scope restores dispatch state and verifies the actual OOC path.
 */
class ActualOocExecutionScope
{
public:
  ActualOocExecutionScope()
  : m_OriginalForceOoc(ForceOocAlgorithm())
  , m_OriginalForceInCore(ForceInCoreAlgorithm())
  , m_OriginalCounts(GetAlgorithmPathExecutionCounts())
  {
  }

  ~ActualOocExecutionScope()
  {
    ForceOocAlgorithm() = m_OriginalForceOoc;
    ForceInCoreAlgorithm() = m_OriginalForceInCore;
    SetAlgorithmPathExecutionCounts(m_OriginalCounts);
  }

  ActualOocExecutionScope(const ActualOocExecutionScope&) = delete;
  ActualOocExecutionScope(ActualOocExecutionScope&&) noexcept = delete;
  ActualOocExecutionScope& operator=(const ActualOocExecutionScope&) = delete;
  ActualOocExecutionScope& operator=(ActualOocExecutionScope&&) noexcept = delete;

  template <typename CallableT>
  decltype(auto) execute(CallableT&& callable)
  {
    ResetAlgorithmPathExecutionCounts();
    ForceOocAlgorithm() = false;
    ForceInCoreAlgorithm() = false;
    return std::invoke(std::forward<CallableT>(callable));
  }

  static void RequireOocStoreExecution()
  {
    const AlgorithmPathExecutionCounts counts = GetAlgorithmPathExecutionCounts();
    INFO("Dispatch counts: in-core=" << counts.in_core << ", OOC=" << counts.out_of_core << ", OOC/resident=" << counts.out_of_core_on_in_memory_store
                                     << ", OOC/OOC=" << counts.out_of_core_on_out_of_core_store << ", in-core/resident=" << counts.in_core_on_in_memory_store
                                     << ", in-core/OOC=" << counts.in_core_on_out_of_core_store);
    REQUIRE(counts.out_of_core > 0);
    REQUIRE(counts.in_core == 0);
    REQUIRE(counts.out_of_core_on_out_of_core_store > 0);
    REQUIRE(counts.out_of_core_on_in_memory_store == 0);
    REQUIRE(counts.in_core_on_in_memory_store == 0);
    REQUIRE(counts.in_core_on_out_of_core_store == 0);
  }

private:
  bool m_OriginalForceOoc = false;
  bool m_OriginalForceInCore = false;
  AlgorithmPathExecutionCounts m_OriginalCounts;
};

namespace
{
/**
 * @brief Creates a feature fixture for bounded output tests.
 * @param geometryKind Selects Image 2D, Image 3D, or RectGrid data.
 * @param numFeatures Number of feature tuples.
 * @param[in]
 * useConfiguredStore Store selection.
 * @return The populated DataStructure.
 */
DataStructure CreateFeatureOutputDataStructure(FeatureOutputGeometry geometryKind, usize numFeatures, bool useConfiguredStore)
{
  REQUIRE(numFeatures >= 7);
  DataStructure dataStructure;
  ShapeType cellShape;
  std::vector<int32> featureIdsValues;
  const int32 blockFeatureId = static_cast<int32>(numFeatures > k_OutputBlockTuples ? k_OutputBlockTuples : numFeatures - 2);
  const int32 finalFeatureId = static_cast<int32>(numFeatures - 1);

  if(geometryKind == FeatureOutputGeometry::Image2D)
  {
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeomName);
    REQUIRE(imageGeomPtr != nullptr);
    REQUIRE(imageGeomPtr->setSpacing({2.0f, 3.0f, 5.0f}).valid());
    REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
    imageGeomPtr->setDimensions({3, 2, 1});
    cellShape = {1, 2, 3};
    featureIdsValues = {0, 1, 1, blockFeatureId, finalFeatureId, finalFeatureId};
  }
  else if(geometryKind == FeatureOutputGeometry::Image3D)
  {
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeomName);
    REQUIRE(imageGeomPtr != nullptr);
    REQUIRE(imageGeomPtr->setSpacing({2.0f, 3.0f, 4.0f}).valid());
    REQUIRE(imageGeomPtr->setOrigin({0.0f, 0.0f, 0.0f}).valid());
    imageGeomPtr->setDimensions({3, 2, 2});
    cellShape = {2, 2, 3};
    featureIdsValues = {0, 1, 1, 2, blockFeatureId, finalFeatureId, 1, 2, 2, blockFeatureId, finalFeatureId, finalFeatureId};
  }
  else
  {
    auto* rectGridGeomPtr = RectGridGeom::Create(dataStructure, k_ImageGeomName);
    REQUIRE(rectGridGeomPtr != nullptr);
    rectGridGeomPtr->setDimensions({3, 2, 2});
    cellShape = {2, 2, 3};

    auto* xBoundsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "xBounds", {4}, {1}, rectGridGeomPtr->getId());
    auto* yBoundsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "yBounds", {3}, {1}, rectGridGeomPtr->getId());
    auto* zBoundsPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "zBounds", {3}, {1}, rectGridGeomPtr->getId());
    REQUIRE(xBoundsPtr != nullptr);
    REQUIRE(yBoundsPtr != nullptr);
    REQUIRE(zBoundsPtr != nullptr);
    constexpr std::array<float32, 4> k_XBounds = {0.0f, 1.0f, 3.0f, 6.0f};
    constexpr std::array<float32, 3> k_YBounds = {0.0f, 4.0f, 9.0f};
    constexpr std::array<float32, 3> k_ZBounds = {0.0f, 2.0f, 5.0f};
    auto xBoundsPtrWriteResult = xBoundsPtr->getDataStoreRef().copyFromBuffer(0, k_XBounds);
    SIMPLNX_RESULT_REQUIRE_VALID(xBoundsPtrWriteResult);
    auto yBoundsPtrWriteResult = yBoundsPtr->getDataStoreRef().copyFromBuffer(0, k_YBounds);
    SIMPLNX_RESULT_REQUIRE_VALID(yBoundsPtrWriteResult);
    auto zBoundsPtrWriteResult = zBoundsPtr->getDataStoreRef().copyFromBuffer(0, k_ZBounds);
    SIMPLNX_RESULT_REQUIRE_VALID(zBoundsPtrWriteResult);
    const auto boundsResult = rectGridGeomPtr->setBounds(xBoundsPtr, yBoundsPtr, zBoundsPtr);
    SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);
    featureIdsValues = {0, 1, 1, 2, blockFeatureId, finalFeatureId, 1, 2, 2, blockFeatureId, finalFeatureId, finalFeatureId};
  }

  auto& gridGeom = GetRequiredDataRef<IGridGeometry>(dataStructure, k_ImageGeomPath);
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, cellShape, gridGeom.getId());
  REQUIRE(cellDataPtr != nullptr);
  gridGeom.setCellData(*cellDataPtr);
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, k_FeatureAMName, {numFeatures}, gridGeom.getId());
  REQUIRE(featureDataPtr != nullptr);

  std::shared_ptr<Int32AbstractDataStoreType> featureIdsStore;
  if(useConfiguredStore)
  {
    featureIdsStore = data_store_utilities::CreateDataStore<int32>(dataStructure, k_FeatureIdsPath, cellShape, {1});
  }
  else
  {
    featureIdsStore = std::make_shared<Int32DataStoreType>(cellShape, ShapeType{1}, std::optional<int32>{0});
  }
  REQUIRE(featureIdsStore != nullptr);
  auto* featureIdsPtr = Int32ArrayType::Create(dataStructure, k_FeatureIdsName, featureIdsStore, cellDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  auto featureIdsStoreWriteResult = featureIdsStore->copyFromBuffer(0, featureIdsValues);
  SIMPLNX_RESULT_REQUIRE_VALID(featureIdsStoreWriteResult);
  return dataStructure;
}

/**
 * @brief Adds observed output arrays to a feature fixture.
 * @param dataStructure Receives the output arrays.
 * @param rejectScalarWrites True to throw on a scalar output write.
 * @return
 * Shared output stores for behavior checks.
 */
ObservedFeatureOutputs AddObservedFeatureOutputs(DataStructure& dataStructure, bool rejectScalarWrites)
{
  auto& featureData = GetRequiredDataRef<AttributeMatrix>(dataStructure, k_FeatureAMPath);
  const usize numFeatures = featureData.getNumberOfTuples();
  ObservedFeatureOutputs outputs{
      .num_elements = std::make_shared<ObservedDataStore<int32>>(numFeatures, rejectScalarWrites),
      .volumes = std::make_shared<ObservedDataStore<float32>>(numFeatures, rejectScalarWrites),
      .equivalent_diameters = std::make_shared<ObservedDataStore<float32>>(numFeatures, rejectScalarWrites),
  };
  REQUIRE(Int32ArrayType::Create(dataStructure, k_NumElementsName, outputs.num_elements, featureData.getId()) != nullptr);
  REQUIRE(Float32ArrayType::Create(dataStructure, k_VolumesName, outputs.volumes, featureData.getId()) != nullptr);
  REQUIRE(Float32ArrayType::Create(dataStructure, k_EquivalentDiametersName, outputs.equivalent_diameters, featureData.getId()) != nullptr);
  return outputs;
}

/**
 * @brief Runs the scanline implementation directly.
 * @param dataStructure Contains the analytical fixture and outputs.
 * @param shouldCancel Signals cancellation.
 * @return The scanline
 * execution result.
 */
Result<> RunFeatureOutputScanline(DataStructure& dataStructure, const std::atomic_bool& shouldCancel)
{
  ComputeFeatureSizesInputValues inputValues;
  inputValues.equivalent_diameters_name = k_EquivalentDiametersName;
  inputValues.feature_attribute_matrix_path = k_FeatureAMPath;
  inputValues.feature_ids_path = k_FeatureIdsPath;
  inputValues.input_image_geometry_path = k_ImageGeomPath;
  inputValues.num_elements_name = k_NumElementsName;
  inputValues.save_element_sizes = false;
  inputValues.volumes_name = k_VolumesName;
  return ComputeFeatureSizesScanline(dataStructure, IFilter::MessageHandler{}, shouldCancel, &inputValues)();
}

/**
 * @brief Verifies analytical feature outputs for a generated fixture.
 * @param dataStructure Contains the generated outputs.
 * @param geometryKind Selects the expected measurements.
 *
 * @param[in] numFeatures Feature count.
 */
void ValidateFeatureOutputFixture(const DataStructure& dataStructure, FeatureOutputGeometry geometryKind, usize numFeatures)
{
  const auto& numElements = GetRequiredDataRef<Int32ArrayType>(dataStructure, k_NumElementsPath);
  const auto& volumes = GetRequiredDataRef<Float32ArrayType>(dataStructure, k_VolumesPath);
  const auto& equivalentDiameters = GetRequiredDataRef<Float32ArrayType>(dataStructure, k_EquivalentDiametersPath);
  const usize blockFeatureId = numFeatures > k_OutputBlockTuples ? k_OutputBlockTuples : numFeatures - 2;
  const usize finalFeatureId = numFeatures - 1;

  CHECK(numElements[0] == 0);
  CHECK(volumes[0] == 0.0f);
  CHECK(equivalentDiameters[0] == 0.0f);

  if(geometryKind == FeatureOutputGeometry::Image2D)
  {
    CHECK(numElements[1] == 2);
    CHECK(numElements[2] == 0);
    CHECK(numElements[blockFeatureId] == 1);
    CHECK(numElements[finalFeatureId] == 2);
    // The cell area is 2*3 = 6. The flat Z spacing of 5 is ignored.
    CHECK(volumes[1] == Approx(12.0f));
    CHECK(volumes[2] == Approx(0.0f));
    CHECK(volumes[blockFeatureId] == Approx(6.0f));
    CHECK(volumes[finalFeatureId] == Approx(12.0f));
    // 2*sqrt(12/pi) = 3.9088201 and 2*sqrt(6/pi) = 2.7639532.
    CHECK(equivalentDiameters[1] == Approx(3.9088201f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[blockFeatureId] == Approx(2.7639532f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[finalFeatureId] == Approx(3.9088201f).epsilon(k_RelativeTolerance));
  }
  else if(geometryKind == FeatureOutputGeometry::Image3D)
  {
    CHECK(numElements[1] == 3);
    CHECK(numElements[3] == 0);
    CHECK(numElements[blockFeatureId] == 2);
    CHECK(numElements[finalFeatureId] == 3);
    CHECK(volumes[1] == Approx(72.0f));
    CHECK(volumes[3] == Approx(0.0f));
    CHECK(volumes[blockFeatureId] == Approx(48.0f));
    CHECK(volumes[finalFeatureId] == Approx(72.0f));
    CHECK(equivalentDiameters[1] == Approx(5.1615243f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[blockFeatureId] == Approx(4.5090065f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[finalFeatureId] == Approx(5.1615243f).epsilon(k_RelativeTolerance));
  }
  else
  {
    CHECK(numElements[1] == 3);
    CHECK(numElements[3] == 0);
    CHECK(numElements[blockFeatureId] == 2);
    CHECK(numElements[finalFeatureId] == 3);
    CHECK(volumes[1] == Approx(52.0f));
    CHECK(volumes[3] == Approx(0.0f));
    CHECK(volumes[blockFeatureId] == Approx(35.0f));
    CHECK(volumes[finalFeatureId] == Approx(105.0f));
    CHECK(equivalentDiameters[1] == Approx(4.6309304f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[blockFeatureId] == Approx(4.0584154f).epsilon(k_RelativeTolerance));
    CHECK(equivalentDiameters[finalFeatureId] == Approx(5.8532476f).epsilon(k_RelativeTolerance));
  }
}

/**
 * @brief Creates a two-dimensional ImageGeom feature fixture.
 * @return The populated DataStructure.
 */
DataStructure Create2DImageDataStructure()
{
  DataStructure dataStructure = {};
  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeomName);
  REQUIRE(imageGeomPtr->setSpacing(FloatVec3Type{std::array<float32, 3>{20.2f, 0.1f, 1.0f}}).valid());
  REQUIRE(imageGeomPtr->setOrigin(FloatVec3Type{std::array<float32, 3>{0.0f, 0.0f, 0.0f}}).valid());
  imageGeomPtr->setDimensions(SizeVec3Type{std::array<usize, 3>{5, 5, 1}});

  AttributeMatrix* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, ShapeType{5, 5, 1}, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  Int32ArrayType* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_FeatureIdsName, cellDataPtr->getShape(), ShapeType{1}, cellDataPtr->getId());

  AttributeMatrix::Create(dataStructure, k_FeatureAMName, ShapeType{4}, imageGeomPtr->getId());

  // clang-format off
  // The following values are the analytical outputs.
  // One cell has area 2.02.
  // Feature element counts are 0 11 1 13.
  // Feature areas are 0.0 22.22 2.02 26.26.
  // Equivalent diameters are 0.0 5.319 1.6037 5.782.
  const std::array<uint8, 25> featureIdsArray = {
    1, 2, 3, 3, 3,
    1, 1, 1, 1, 1,
    1, 1, 1, 3, 3,
    3, 3, 1, 1, 3,
    3, 3, 3, 3, 3
  };
  // clang-format on

  for(usize i = 0; i < featureIdsPtr->getNumberOfTuples(); i++)
  {
    featureIdsPtr->setValue(i, featureIdsArray[i]);
  }

  return dataStructure;
}

/**
 * @brief Compares two-dimensional feature sizes with analytical values.
 * @param dataStructure Contains the generated size arrays.
 */
void Validate2DImageDataStructure(const DataStructure& dataStructure)
{
  // The following values are the analytical outputs.
  // One cell has area 2.02.
  // Feature element counts are 0 11 1 13.
  const auto& numElements = dataStructure.getDataRefAs<Int32ArrayType>(k_NumElementsPath);
  REQUIRE(numElements.getValue(1) == 11);
  REQUIRE(numElements.getValue(2) == 1);
  REQUIRE(numElements.getValue(3) == 13);
  // Feature areas are 0.0 22.22 2.02 26.26.
  const auto& areas = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumesPath);
  REQUIRE(areas.getValue(1) == Approx(22.220001f).epsilon(k_RelativeTolerance));
  REQUIRE(areas.getValue(2) == Approx(2.0200002f).epsilon(k_RelativeTolerance));
  REQUIRE(areas.getValue(3) == Approx(26.260002f).epsilon(k_RelativeTolerance));
  // Equivalent diameters are 0.0 5.318964 1.603728 5.78232.
  const auto& equivalentDiameters = dataStructure.getDataRefAs<Float32ArrayType>(k_EquivalentDiametersPath);
  REQUIRE(equivalentDiameters.getValue(1) == Approx(5.3189644f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(2) == Approx(1.60372818f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(3) == Approx(5.7823243f).epsilon(k_RelativeTolerance));
}

/**
 * @brief Creates a three-dimensional ImageGeom feature fixture.
 * @return The populated DataStructure.
 */
DataStructure Create3DImageDataStructure()
{
  DataStructure dataStructure = {};
  ImageGeom* imageGeomPtr = ImageGeom::Create(dataStructure, k_ImageGeomName);
  REQUIRE(imageGeomPtr->setSpacing(FloatVec3Type{std::array<float32, 3>{1.2f, 0.9f, 2.1f}}).valid());
  REQUIRE(imageGeomPtr->setOrigin(FloatVec3Type{std::array<float32, 3>{0.0f, 0.0f, 0.0f}}).valid());
  imageGeomPtr->setDimensions(SizeVec3Type{std::array<usize, 3>{5, 5, 5}});

  AttributeMatrix* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, ShapeType{5, 5, 5}, imageGeomPtr->getId());
  imageGeomPtr->setCellData(*cellDataPtr);

  Int32ArrayType* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_FeatureIdsName, cellDataPtr->getShape(), ShapeType{1}, cellDataPtr->getId());

  AttributeMatrix::Create(dataStructure, k_FeatureAMName, ShapeType{4}, imageGeomPtr->getId());

  // clang-format off
  // The following values are the analytical outputs.
  // One cell has volume 2.268.
  // Feature element counts are 0 73 29 23.
  // Feature volumes are 0.0 165.564 65.772 52.164.
  // Equivalent diameters are 0.0 6.813 5.008 4.636.
  const std::array<uint8, 125> featureIdsArray = {
    1, 2, 2, 2, 2,
    1, 1, 1, 1, 1,
    1, 1, 1, 2, 2,
    2, 2, 1, 1, 2,
    2, 2, 2, 2, 2,

    1, 1, 1, 1, 1,
    1, 1, 1, 1, 1,
    1, 1, 1, 1, 1,
    1, 1, 1, 1, 1,
    1, 1, 1, 1, 1,

    3, 3, 3, 3, 1,
    1, 3, 1, 3, 3,
    2, 2, 1, 1, 1,
    2, 2, 1, 1, 3,
    2, 2, 1, 3, 3,

    3, 2, 2, 1, 1,
    3, 2, 1, 1, 1,
    3, 1, 1, 1, 1,
    3, 2, 1, 2, 1,
    3, 2, 2, 2, 2,

    3, 1, 3, 1, 1,
    1, 1, 1, 1, 1,
    3, 1, 1, 1, 3,
    1, 1, 1, 3, 1,
    3, 1, 3, 1, 3
  };
  // clang-format on

  for(usize i = 0; i < featureIdsPtr->getNumberOfTuples(); i++)
  {
    featureIdsPtr->setValue(i, featureIdsArray[i]);
  }

  return dataStructure;
}

/**
 * @brief Compares three-dimensional ImageGeom feature sizes with analytical values.
 * @param dataStructure Contains the generated size arrays.
 */
void Validate3DImageDataStructure(const DataStructure& dataStructure)
{
  // The following values are the analytical outputs.
  // One cell has volume 2.268.
  // Feature element counts are 0 73 29 23.
  const auto& numElements = dataStructure.getDataRefAs<Int32ArrayType>(k_NumElementsPath);
  REQUIRE(numElements.getValue(1) == 73);
  REQUIRE(numElements.getValue(2) == 29);
  REQUIRE(numElements.getValue(3) == 23);
  // Feature volumes are 0.0 165.564 65.772 52.164.
  const auto& volumes = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumesPath);
  REQUIRE(volumes.getValue(1) == Approx(165.564f).epsilon(k_RelativeTolerance));
  REQUIRE(volumes.getValue(2) == Approx(65.771995f).epsilon(k_RelativeTolerance));
  REQUIRE(volumes.getValue(3) == Approx(52.163997f).epsilon(k_RelativeTolerance));
  // Equivalent diameters are 0.0 6.81275 5.00819 4.63579.
  const auto& equivalentDiameters = dataStructure.getDataRefAs<Float32ArrayType>(k_EquivalentDiametersPath);
  REQUIRE(equivalentDiameters.getValue(1) == Approx(6.8127493f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(2) == Approx(5.0081901f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(3) == Approx(4.6357936f).epsilon(k_RelativeTolerance));
}

/**
 * @brief Creates a nonuniform RectGridGeom feature fixture.
 * @return The populated DataStructure.
 */
DataStructure CreateRectGridDataStructure()
{
  DataStructure dataStructure = {};
  RectGridGeom* rectGridGeomPtr = RectGridGeom::Create(dataStructure, k_ImageGeomName);
  rectGridGeomPtr->setDimensions(SizeVec3Type{std::array<usize, 3>{4, 4, 4}});

  // X bounds are 0.0f, 0.6f, 0.9f, 2.1f, 13.0f.
  Float32ArrayType* xBoundsArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "xBounds", ShapeType{5}, ShapeType{1}, rectGridGeomPtr->getId());
  xBoundsArrayPtr->setValue(0, 0.0f);
  xBoundsArrayPtr->setValue(1, 0.6f);
  xBoundsArrayPtr->setValue(2, 0.9f);
  xBoundsArrayPtr->setValue(3, 2.1f);
  xBoundsArrayPtr->setValue(4, 13.0f);

  // Y bounds are 0.0f, 0.1f, 1.0f, 10.0f, 100.0f.
  Float32ArrayType* yBoundsArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "yBounds", ShapeType{5}, ShapeType{1}, rectGridGeomPtr->getId());
  yBoundsArrayPtr->setValue(0, 0.0f);
  yBoundsArrayPtr->setValue(1, 0.1f);
  yBoundsArrayPtr->setValue(2, 1.0f);
  yBoundsArrayPtr->setValue(3, 10.0f);
  yBoundsArrayPtr->setValue(4, 100.0f);

  // Z bounds are 0.0f, 1.0f, 1.2f, 2.0f, 2.1f.
  Float32ArrayType* zBoundsArrayPtr = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, "zBounds", ShapeType{5}, ShapeType{1}, rectGridGeomPtr->getId());
  zBoundsArrayPtr->setValue(0, 0.0f);
  zBoundsArrayPtr->setValue(1, 1.0f);
  zBoundsArrayPtr->setValue(2, 1.2f);
  zBoundsArrayPtr->setValue(3, 2.0f);
  zBoundsArrayPtr->setValue(4, 2.1f);
  const auto boundsResult = rectGridGeomPtr->setBounds(xBoundsArrayPtr, yBoundsArrayPtr, zBoundsArrayPtr);
  SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);

  AttributeMatrix* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, ShapeType{4, 4, 4}, rectGridGeomPtr->getId());
  rectGridGeomPtr->setCellData(*cellDataPtr);

  Int32ArrayType* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_FeatureIdsName, cellDataPtr->getShape(), ShapeType{1}, cellDataPtr->getId());

  AttributeMatrix::Create(dataStructure, k_FeatureAMName, ShapeType{4}, rectGridGeomPtr->getId());

  // clang-format off
  // The following values are the analytical outputs.
  // Feature element counts are 0 39 15 10.
  // Feature volumes are 0.0 2362.434 352.462 15.104.
  // Equivalent diameters are 0.0 16.5242 8.76404 3.06689.
  const std::array<uint8, 64> featureIdsArray = {
    1, 2, 2, 2,
    1, 1, 1, 1,
    1, 1, 1, 2,
    2, 2, 1, 1,

    1, 1, 1, 1,
    1, 1, 1, 1,
    1, 1, 1, 1,
    1, 1, 1, 1,

    3, 3, 3, 3,
    1, 3, 1, 3,
    2, 2, 1, 1,
    2, 2, 1, 1,

    3, 2, 2, 1,
    3, 2, 1, 1,
    3, 1, 1, 1,
    3, 2, 1, 2,
  };
  // clang-format on

  for(usize i = 0; i < featureIdsPtr->getNumberOfTuples(); i++)
  {
    featureIdsPtr->setValue(i, featureIdsArray[i]);
  }

  return dataStructure;
}

/**
 * @brief Compares RectGridGeom feature sizes with analytical values.
 * @param dataStructure Contains the generated size arrays.
 */
void ValidateRectGridDataStructure(const DataStructure& dataStructure)
{
  // The following values are the analytical outputs.
  // Feature element counts are 0 39 15 10.
  const auto& numElements = dataStructure.getDataRefAs<Int32ArrayType>(k_NumElementsPath);
  REQUIRE(numElements.getValue(1) == 39);
  REQUIRE(numElements.getValue(2) == 15);
  REQUIRE(numElements.getValue(3) == 10);
  // Feature volumes are 0.0 2362.434 352.462 15.104.
  const auto& volumes = dataStructure.getDataRefAs<Float32ArrayType>(k_VolumesPath);
  REQUIRE(volumes.getValue(1) == Approx(2362.43384f).epsilon(k_RelativeTolerance));
  REQUIRE(volumes.getValue(2) == Approx(352.461884f).epsilon(k_RelativeTolerance));
  REQUIRE(volumes.getValue(3) == Approx(15.1039925f).epsilon(k_RelativeTolerance));
  // Equivalent diameters are 0.0 16.5242 8.76404 3.06689.
  const auto& equivalentDiameters = dataStructure.getDataRefAs<Float32ArrayType>(k_EquivalentDiametersPath);
  REQUIRE(equivalentDiameters.getValue(1) == Approx(16.5241966f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(2) == Approx(8.7640428f).epsilon(k_RelativeTolerance));
  REQUIRE(equivalentDiameters.getValue(3) == Approx(3.0668866f).epsilon(k_RelativeTolerance));
}

/**
 * @brief Creates a RectGridGeom fixture with bounds that start at zero.
 * @param extents Cell extents along X, Y, and Z.
 * @param featureIdsValues Feature ID of each cell in raster order.
 * @param numFeatures Number of feature tuples.
 * @return The populated DataStructure.
 */
DataStructure CreateRectGridFromExtents(const std::array<std::vector<float32>, 3>& extents, const std::vector<int32>& featureIdsValues, usize numFeatures)
{
  DataStructure dataStructure;
  auto* rectGridGeomPtr = RectGridGeom::Create(dataStructure, k_ImageGeomName);
  REQUIRE(rectGridGeomPtr != nullptr);
  const SizeVec3Type dims{extents[0].size(), extents[1].size(), extents[2].size()};
  rectGridGeomPtr->setDimensions(dims);

  const std::array<std::string, 3> boundsNames = {"xBounds", "yBounds", "zBounds"};
  std::array<Float32ArrayType*, 3> boundsPtrs = {};
  for(usize axis = 0; axis < 3; axis++)
  {
    boundsPtrs[axis] = Float32ArrayType::CreateWithStore<Float32DataStoreType>(dataStructure, boundsNames[axis], {extents[axis].size() + 1}, {1}, rectGridGeomPtr->getId());
    REQUIRE(boundsPtrs[axis] != nullptr);
    float32 bound = 0.0f;
    boundsPtrs[axis]->setValue(0, bound);
    for(usize i = 0; i < extents[axis].size(); i++)
    {
      bound += extents[axis][i];
      boundsPtrs[axis]->setValue(i + 1, bound);
    }
  }
  const auto boundsResult = rectGridGeomPtr->setBounds(boundsPtrs[0], boundsPtrs[1], boundsPtrs[2]);
  SIMPLNX_RESULT_REQUIRE_VALID(boundsResult);

  const ShapeType cellShape = {dims[2], dims[1], dims[0]};
  auto* cellDataPtr = AttributeMatrix::Create(dataStructure, k_CellAMName, cellShape, rectGridGeomPtr->getId());
  REQUIRE(cellDataPtr != nullptr);
  rectGridGeomPtr->setCellData(*cellDataPtr);
  auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, k_FeatureIdsName, cellShape, {1}, cellDataPtr->getId());
  REQUIRE(featureIdsPtr != nullptr);
  REQUIRE(featureIdsPtr->getNumberOfTuples() == featureIdsValues.size());
  const auto writeResult = featureIdsPtr->getDataStoreRef().copyFromBuffer(0, featureIdsValues);
  SIMPLNX_RESULT_REQUIRE_VALID(writeResult);
  REQUIRE(AttributeMatrix::Create(dataStructure, k_FeatureAMName, {numFeatures}, rectGridGeomPtr->getId()) != nullptr);
  return dataStructure;
}

/**
 * @brief Creates the filter arguments for the generated fixtures.
 * @param saveElementSizes True to retain the element sizes.
 * @return The filter arguments.
 */
Arguments CreateFeatureSizesArguments(bool saveElementSizes)
{
  Arguments args;
  args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(k_ImageGeomPath));
  args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(saveElementSizes));
  args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(k_FeatureIdsPath));
  args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(k_FeatureAMPath));
  args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(k_VolumesName));
  args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(k_EquivalentDiametersName));
  args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(k_NumElementsName));
  return args;
}
} // namespace
} // namespace test

TEST_CASE("SimplnxCore::ComputeFeatureSizesScanline: bounded output writes", "[SimplnxCore][ComputeFeatureSizes][ScanlineOutput]")
{
  const auto [geometryKind, geometryName] = GENERATE(std::make_tuple(test::FeatureOutputGeometry::Image2D, "Image 2D"), std::make_tuple(test::FeatureOutputGeometry::Image3D, "Image 3D"),
                                                     std::make_tuple(test::FeatureOutputGeometry::RectGrid, "RectGrid"));

  DYNAMIC_SECTION(geometryName)
  {
    DataStructure dataStructure = test::CreateFeatureOutputDataStructure(geometryKind, test::k_MultiBlockFeatureCount, false);
    const test::ObservedFeatureOutputs outputs = test::AddObservedFeatureOutputs(dataStructure, true);
    const std::atomic_bool shouldCancel = false;

    Result<> result;
    REQUIRE_NOTHROW(result = test::RunFeatureOutputScanline(dataStructure, shouldCancel));
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    test::ValidateFeatureOutputFixture(dataStructure, geometryKind, test::k_MultiBlockFeatureCount);

    constexpr std::array<test::BulkWriteRecord, 2> k_ExpectedWrites = {{{.start = 1, .count = test::k_OutputBlockTuples}, {.start = test::k_OutputBlockTuples + 1, .count = 2}}};
    CHECK(outputs.num_elements->getBulkWrites() == std::vector<test::BulkWriteRecord>(k_ExpectedWrites.begin(), k_ExpectedWrites.end()));
    CHECK(outputs.volumes->getBulkWrites() == std::vector<test::BulkWriteRecord>(k_ExpectedWrites.begin(), k_ExpectedWrites.end()));
    CHECK(outputs.equivalent_diameters->getBulkWrites() == std::vector<test::BulkWriteRecord>(k_ExpectedWrites.begin(), k_ExpectedWrites.end()));
    CHECK(outputs.num_elements->getScalarWriteCount() == 0);
    CHECK(outputs.volumes->getScalarWriteCount() == 0);
    CHECK(outputs.equivalent_diameters->getScalarWriteCount() == 0);
    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::ComputeFeatureSizesScanline: output write failures stop later writes", "[SimplnxCore][ComputeFeatureSizes][ScanlineOutput]")
{
  enum class FailingOutput : uint8
  {
    NumElements,
    Volumes,
    EquivalentDiameters
  };

  const auto [failingOutput, outputName] = GENERATE(std::make_tuple(FailingOutput::NumElements, "NumElements"), std::make_tuple(FailingOutput::Volumes, "Volumes"),
                                                    std::make_tuple(FailingOutput::EquivalentDiameters, "EquivalentDiameters"));

  DYNAMIC_SECTION(outputName)
  {
    DataStructure dataStructure = test::CreateFeatureOutputDataStructure(test::FeatureOutputGeometry::Image3D, test::k_MultiBlockFeatureCount, false);
    const test::ObservedFeatureOutputs outputs = test::AddObservedFeatureOutputs(dataStructure, false);
    switch(failingOutput)
    {
    case FailingOutput::NumElements:
      outputs.num_elements->failBulkWrite(1, test::k_BulkWriteError);
      break;
    case FailingOutput::Volumes:
      outputs.volumes->failBulkWrite(1, test::k_BulkWriteError);
      break;
    case FailingOutput::EquivalentDiameters:
      outputs.equivalent_diameters->failBulkWrite(1, test::k_BulkWriteError);
      break;
    }

    const std::atomic_bool shouldCancel = false;
    const Result<> result = test::RunFeatureOutputScanline(dataStructure, shouldCancel);
    REQUIRE(result.invalid());
    REQUIRE_FALSE(result.errors().empty());
    CHECK(result.errors().front().code == test::k_BulkWriteError);

    const usize expectedNumElementsWrites = 1;
    const usize expectedVolumeWrites = failingOutput == FailingOutput::NumElements ? 0 : 1;
    const usize expectedDiameterWrites = failingOutput == FailingOutput::EquivalentDiameters ? 1 : 0;
    CHECK(outputs.num_elements->getBulkWrites().size() == expectedNumElementsWrites);
    CHECK(outputs.volumes->getBulkWrites().size() == expectedVolumeWrites);
    CHECK(outputs.equivalent_diameters->getBulkWrites().size() == expectedDiameterWrites);
  }
}

TEST_CASE("SimplnxCore::ComputeFeatureSizesScanline: cancellation preserves completed output blocks", "[SimplnxCore][ComputeFeatureSizes][ScanlineOutput]")
{
  DataStructure dataStructure = test::CreateFeatureOutputDataStructure(test::FeatureOutputGeometry::Image3D, test::k_MultiBlockFeatureCount, false);
  const test::ObservedFeatureOutputs outputs = test::AddObservedFeatureOutputs(dataStructure, false);
  std::atomic_bool shouldCancel = false;
  outputs.equivalent_diameters->setWriteObserver([&shouldCancel](usize callIndex) {
    if(callIndex == 1)
    {
      shouldCancel.store(true);
    }
  });

  const Result<> result = test::RunFeatureOutputScanline(dataStructure, shouldCancel);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(shouldCancel.load());

  const auto& numElements = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_NumElementsPath);
  const auto& volumes = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_VolumesPath);
  const auto& equivalentDiameters = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_EquivalentDiametersPath);
  CHECK(numElements[test::k_OutputBlockTuples] == 2);
  CHECK(volumes[test::k_OutputBlockTuples] == Approx(48.0f));
  CHECK(equivalentDiameters[test::k_OutputBlockTuples] == Approx(4.5090065f).epsilon(test::k_RelativeTolerance));
  CHECK(numElements[test::k_MultiBlockFeatureCount - 1] == 0);
  CHECK(volumes[test::k_MultiBlockFeatureCount - 1] == 0.0f);
  CHECK(equivalentDiameters[test::k_MultiBlockFeatureCount - 1] == 0.0f);

  const std::vector<test::BulkWriteRecord> expectedWrites = {{.start = 1, .count = test::k_OutputBlockTuples}};
  CHECK(outputs.num_elements->getBulkWrites() == expectedWrites);
  CHECK(outputs.volumes->getBulkWrites() == expectedWrites);
  CHECK(outputs.equivalent_diameters->getBulkWrites() == expectedWrites);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: real OOC output writes preserve analytical values", "[SimplnxCore][ComputeFeatureSizes][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  auto& ioCollection = data_store_utilities::GetIOCollection();
  if(!ioCollection.hasDataStoreCreationFunction("HDF5-OOC"))
  {
#if SIMPLNX_TEST_ALGORITHM_PATH == 1
    FAIL("The OOC-only build did not register HDF5-OOC storage.");
#endif
    WARN("HDF5-OOC storage is unavailable. The in-core build skips the real-store body.");
    return;
  }

  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  constexpr usize k_FeatureCount = 7;
  DataStructure dataStructure = test::CreateFeatureOutputDataStructure(test::FeatureOutputGeometry::Image3D, k_FeatureCount, true);
  const auto& featureIds = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_FeatureIdsPath);
  REQUIRE(featureIds.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(featureIds.getDataFormat() == "HDF5-OOC");

  ComputeFeatureSizesFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
  test::ActualOocExecutionScope executionScope;
  const auto executeResult = executionScope.execute([&] { return filter.execute(dataStructure, args); });
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  test::ActualOocExecutionScope::RequireOocStoreExecution();

  const auto& numElements = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_NumElementsPath);
  const auto& volumes = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_VolumesPath);
  const auto& equivalentDiameters = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_EquivalentDiametersPath);
  REQUIRE(numElements.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(volumes.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(equivalentDiameters.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(numElements.getDataFormat() == "HDF5-OOC");
  REQUIRE(volumes.getDataFormat() == "HDF5-OOC");
  REQUIRE(equivalentDiameters.getDataFormat() == "HDF5-OOC");
  test::ValidateFeatureOutputFixture(dataStructure, test::FeatureOutputGeometry::Image3D, k_FeatureCount);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: real OOC multi-block output writes", "[SimplnxCore][ComputeFeatureSizes][.OocStoreContract]")
{
  unit_test::LoadPlugins();
  auto& ioCollection = data_store_utilities::GetIOCollection();
  REQUIRE(ioCollection.hasDataStoreCreationFunction("HDF5-OOC"));

  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceOutOfCore, 1);
  DataStructure dataStructure = test::CreateFeatureOutputDataStructure(test::FeatureOutputGeometry::Image3D, test::k_MultiBlockFeatureCount, true);
  const auto& featureIds = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_FeatureIdsPath);
  REQUIRE(featureIds.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(featureIds.getDataFormat() == "HDF5-OOC");

  ComputeFeatureSizesFilter filter;
  Arguments args = filter.getDefaultArguments();
  args.insertOrAssign(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
  args.insertOrAssign(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
  test::ActualOocExecutionScope executionScope;
  const auto executeResult = executionScope.execute([&] { return filter.execute(dataStructure, args); });
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  test::ActualOocExecutionScope::RequireOocStoreExecution();

  const auto& numElements = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_NumElementsPath);
  const auto& volumes = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_VolumesPath);
  const auto& equivalentDiameters = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_EquivalentDiametersPath);
  REQUIRE(numElements.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(volumes.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(equivalentDiameters.getIDataStoreRef().getStoreType() == IDataStore::StoreType::OutOfCore);
  REQUIRE(numElements.getDataFormat() == "HDF5-OOC");
  REQUIRE(volumes.getDataFormat() == "HDF5-OOC");
  REQUIRE(equivalentDiameters.getDataFormat() == "HDF5-OOC");
  test::ValidateFeatureOutputFixture(dataStructure, test::FeatureOutputGeometry::Image3D, test::k_MultiBlockFeatureCount);
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Image 2D", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::Create2DImageDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions, 3);
    unit_test::RequireAutomaticCreateArrayActions(preflightResult.output_actions, std::vector<DataPath>{test::k_FeatureAMPath.createChildPath(test::k_VolumesName),
                                                                                                        test::k_FeatureAMPath.createChildPath(test::k_EquivalentDiametersName),
                                                                                                        test::k_FeatureAMPath.createChildPath(test::k_NumElementsName)});
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::Validate2DImageDataStructure(dataStructure);

  // The geometry must not retain per-cell element sizes when storage is disabled.
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(test::k_ImageGeomPath);
  REQUIRE_FALSE(imageGeom.getElementSizesId().has_value());
  REQUIRE(imageGeom.getElementSizes() == nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_image.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

// A 2D image has true 2D areas: the product of the two nonflat spacings, as in DREAM3D 6.5.171.
// Thus, four cells with nonflat spacings 2 and 3 have area 24.
// A flat spacing of 1 would hide a product of all three spacings, so this fixture uses flat spacing 5.
// It also rotates the flat axis to prevent an axis-specific implementation from passing.
TEST_CASE("SimplnxCore::ComputeFeatureSizes: 2D area excludes the flat-dimension spacing", "[SimplnxCore][ComputeFeatureSizes][2DFlatSpacing]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);
  auto [label, dims, spacing] =
      GENERATE(std::make_tuple("flat Z", SizeVec3Type{2, 2, 1}, FloatVec3Type{2.0f, 3.0f, 5.0f}), std::make_tuple("flat X", SizeVec3Type{1, 2, 2}, FloatVec3Type{5.0f, 2.0f, 3.0f}),
               std::make_tuple("flat Y", SizeVec3Type{2, 1, 2}, FloatVec3Type{2.0f, 5.0f, 3.0f}));

  DYNAMIC_SECTION(label)
  {
    // All four cells belong to feature 1. The two nonflat spacings are always 2 and 3.
    // Each cell therefore has area 6, and the feature has area 24.
    // The flat-axis spacing is 5 and does not belong in the area product.
    // The saved element sizes are always the 3D cell volume 2*3*5 = 30.
    const bool saveElementSizes = GENERATE(false, true);
    CAPTURE(saveElementSizes);
    DataStructure dataStructure;
    auto* imageGeomPtr = ImageGeom::Create(dataStructure, test::k_ImageGeomName);
    REQUIRE(imageGeomPtr->setSpacing(spacing).valid());
    REQUIRE(imageGeomPtr->setOrigin(FloatVec3Type{0.0f, 0.0f, 0.0f}).valid());
    imageGeomPtr->setDimensions(dims);

    const ShapeType tupleShape{dims[2], dims[1], dims[0]};
    auto* cellDataPtr = AttributeMatrix::Create(dataStructure, test::k_CellAMName, tupleShape, imageGeomPtr->getId());
    imageGeomPtr->setCellData(*cellDataPtr);
    auto* featureIdsPtr = Int32ArrayType::CreateWithStore<Int32DataStoreType>(dataStructure, test::k_FeatureIdsName, cellDataPtr->getShape(), ShapeType{1}, cellDataPtr->getId());
    featureIdsPtr->fill(1);
    AttributeMatrix::Create(dataStructure, test::k_FeatureAMName, ShapeType{2}, imageGeomPtr->getId());

    ComputeFeatureSizesFilter filter;
    Arguments args;
    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(saveElementSizes));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));

    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

    const auto& areas = dataStructure.getDataRefAs<Float32ArrayType>(test::k_VolumesPath);
    REQUIRE(areas.getValue(1) == Approx(24.0f));
    // The equivalent circular diameter is 2*sqrt(24/pi) = 5.5279064.
    const auto& equivalentDiameters = dataStructure.getDataRefAs<Float32ArrayType>(test::k_EquivalentDiametersPath);
    REQUIRE(equivalentDiameters.getValue(1) == Approx(5.5279064f).epsilon(test::k_RelativeTolerance));
    const auto& numElements = dataStructure.getDataRefAs<Int32ArrayType>(test::k_NumElementsPath);
    REQUIRE(numElements.getValue(1) == 4);

    const auto* elementSizesPtr = imageGeomPtr->getElementSizes();
    REQUIRE((elementSizesPtr != nullptr) == saveElementSizes);
    if(saveElementSizes)
    {
      REQUIRE(elementSizesPtr->getNumberOfTuples() == 4);
      for(usize i = 0; i < elementSizesPtr->getNumberOfTuples(); i++)
      {
        CAPTURE(i);
        CHECK(elementSizesPtr->getValue(i) == 30.0f);
      }
    }

    unit_test::CheckArraysInheritTupleDims(dataStructure);
  }
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Rectilinear Grid 2D area excludes the flat extent", "[SimplnxCore][ComputeFeatureSizes][2DFlatSpacing]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // The first active axis has cell extents 1, 2 and 4. The second has 3 and 5. The flat axis has extent 7.
  const std::vector<float32> first = {1.0f, 2.0f, 4.0f};
  const std::vector<float32> second = {3.0f, 5.0f};
  const std::vector<float32> flat = {7.0f};
  const usize flatAxis = GENERATE(usize{0}, usize{1}, usize{2});
  const bool saveElementSizes = GENERATE(false, true);
  const bool hasStoredSizes = GENERATE(false, true);
  CAPTURE(flatAxis, saveElementSizes, hasStoredSizes);
  const std::array<std::array<std::vector<float32>, 3>, 3> extents = {{{flat, first, second}, {first, flat, second}, {first, second, flat}}};

  // Cell areas in raster order are 1*3, 2*3, 4*3, 1*5, 2*5, 4*5 = 3, 6, 12, 5, 10, 20.
  // Feature 1 has areas 3 + 12 + 20 = 35. Feature 2 has 6 + 5 + 10 = 21. Feature 3 is empty.
  DataStructure dataStructure = test::CreateRectGridFromExtents(extents[flatAxis], {1, 2, 1, 2, 2, 1}, 4);
  auto& rectGridGeom = test::GetRequiredDataRef<RectGridGeom>(dataStructure, test::k_ImageGeomPath);
  if(hasStoredSizes)
  {
    // An element sizes array that existed before the filter must not affect the areas.
    const auto sizesResult = rectGridGeom.findElementSizes(false);
    SIMPLNX_RESULT_REQUIRE_VALID(sizesResult);
    const Float32ArrayType* elementSizesPtr = rectGridGeom.getElementSizes();
    REQUIRE(elementSizesPtr != nullptr);
    auto* storedSizesPtr = dataStructure.getDataAs<Float32ArrayType>(elementSizesPtr->getId());
    REQUIRE(storedSizesPtr != nullptr);
    storedSizesPtr->fill(999.0f);
  }

  const ComputeFeatureSizesFilter filter;
  const auto executeResult = scope.executeFilter(filter, dataStructure, test::CreateFeatureSizesArguments(saveElementSizes));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  const auto& numElements = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_NumElementsPath);
  CHECK(numElements[1] == 3);
  CHECK(numElements[2] == 3);
  CHECK(numElements[3] == 0);
  const auto& areas = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_VolumesPath);
  CHECK(areas[1] == 35.0f);
  CHECK(areas[2] == 21.0f);
  CHECK(areas[3] == 0.0f);
  // 2*sqrt(35/pi) = 6.6755812 and 2*sqrt(21/pi) = 5.1708829.
  const auto& equivalentDiameters = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_EquivalentDiametersPath);
  CHECK(equivalentDiameters[1] == Approx(6.6755812f).epsilon(test::k_RelativeTolerance));
  CHECK(equivalentDiameters[2] == Approx(5.1708829f).epsilon(test::k_RelativeTolerance));
  CHECK(equivalentDiameters[3] == 0.0f);

  const auto* elementSizesPtr = rectGridGeom.getElementSizes();
  REQUIRE((elementSizesPtr != nullptr) == (saveElementSizes || hasStoredSizes));
  if(hasStoredSizes)
  {
    CHECK(elementSizesPtr->getValue(0) == 999.0f);
  }
  else if(saveElementSizes)
  {
    // The saved sizes are the 3D cell volumes: each area times the flat extent 7.
    constexpr std::array<float32, 6> k_CellVolumes = {21.0f, 42.0f, 84.0f, 35.0f, 70.0f, 140.0f};
    REQUIRE(elementSizesPtr->getNumberOfTuples() == k_CellVolumes.size());
    for(usize i = 0; i < k_CellVolumes.size(); i++)
    {
      CAPTURE(i);
      CHECK(elementSizesPtr->getValue(i) == k_CellVolumes[i]);
    }
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Rectilinear Grid 2D area across read chunks", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  // The scanline algorithm reads 262144 cells at a time. In this 600 x 500 grid, the second read starts inside a row.
  // The first active extents repeat 1, 2, 3, 4 and the second repeat 1, 2.
  constexpr usize k_NumFirst = 600;
  constexpr usize k_NumSecond = 500;
  std::vector<float32> first(k_NumFirst);
  for(usize i = 0; i < k_NumFirst; i++)
  {
    first[i] = static_cast<float32>(i % 4 + 1);
  }
  std::vector<float32> second(k_NumSecond);
  for(usize i = 0; i < k_NumSecond; i++)
  {
    second[i] = static_cast<float32>(i % 2 + 1);
  }
  // Feature 1 has the first 100 columns. Features 2 and 3 have the other columns in the odd and even rows.
  std::vector<int32> featureIds(k_NumFirst * k_NumSecond);
  for(usize row = 0; row < k_NumSecond; row++)
  {
    for(usize column = 0; column < k_NumFirst; column++)
    {
      int32 featureId = 1;
      if(column >= 100)
      {
        featureId = row % 2 == 1 ? 2 : 3;
      }
      featureIds[row * k_NumFirst + column] = featureId;
    }
  }
  const std::vector<float32> flat = {7.0f};
  const usize flatAxis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(flatAxis);
  const std::array<std::array<std::vector<float32>, 3>, 3> extents = {{{flat, first, second}, {first, flat, second}, {first, second, flat}}};
  DataStructure dataStructure = test::CreateRectGridFromExtents(extents[flatAxis], featureIds, 4);

  const ComputeFeatureSizesFilter filter;
  const auto executeResult = scope.executeFilter(filter, dataStructure, test::CreateFeatureSizesArguments(false));
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // The first 100 columns are 25*(1+2+3+4) = 250 wide and the other 500 are 1250 wide.
  // The 250 odd rows are 500 high in total, the 250 even rows 250, and all rows 750.
  const auto& areas = test::GetRequiredDataRef<Float32ArrayType>(dataStructure, test::k_VolumesPath);
  CHECK(areas[1] == 187500.0f); // 250*750.
  CHECK(areas[2] == 625000.0f); // 1250*500.
  CHECK(areas[3] == 312500.0f); // 1250*250.
  const auto& numElements = test::GetRequiredDataRef<Int32ArrayType>(dataStructure, test::k_NumElementsPath);
  CHECK(numElements[1] == 50000);
  CHECK(numElements[2] == 125000);
  CHECK(numElements[3] == 125000);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Rectilinear Grid needs two active axes", "[SimplnxCore][ComputeFeatureSizes]")
{
  const std::vector<float32> active = {1.0f, 2.0f, 4.0f};
  const std::vector<float32> flat = {7.0f};
  const usize activeAxis = GENERATE(usize{0}, usize{1}, usize{2});
  CAPTURE(activeAxis);
  std::array<std::vector<float32>, 3> extents = {flat, flat, flat};
  extents[activeAxis] = active;
  const DataStructure dataStructure = test::CreateRectGridFromExtents(extents, {1, 1, 1}, 2);

  const ComputeFeatureSizesFilter filter;
  const auto preflightResult = filter.preflight(dataStructure, test::CreateFeatureSizesArguments(false));
  SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
  REQUIRE(preflightResult.output_actions.errors().size() == 1);
  const Error& error = preflightResult.output_actions.errors().front();
  CHECK(error.code == -74770);
  CHECK(error.message.find("Rectilinear Grid Geometry 'Image'") != std::string::npos);
  CHECK(error.message.find("Image Geometry") == std::string::npos);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Image 2D with Element Sizes", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::Create2DImageDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(true));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::Validate2DImageDataStructure(dataStructure);

  // The geometry must retain per-cell element sizes when storage is enabled.
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(test::k_ImageGeomPath);
  REQUIRE(imageGeom.getElementSizesId().has_value());
  REQUIRE(imageGeom.getElementSizes() != nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_image.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Image Stack 3D", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::Create3DImageDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::Validate3DImageDataStructure(dataStructure);

  // The geometry must not retain per-cell element sizes when storage is disabled.
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(test::k_ImageGeomPath);
  REQUIRE_FALSE(imageGeom.getElementSizesId().has_value());
  REQUIRE(imageGeom.getElementSizes() == nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_image_stack.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Image Stack 3D with Element Size", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::Create3DImageDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(true));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::Validate3DImageDataStructure(dataStructure);

  // The geometry must retain per-cell element sizes when storage is enabled.
  const auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(test::k_ImageGeomPath);
  REQUIRE(imageGeom.getElementSizesId().has_value());
  REQUIRE(imageGeom.getElementSizes() != nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_image_stack_w_element_sizes.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Rectilinear Grid", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::CreateRectGridDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::ValidateRectGridDataStructure(dataStructure);

  // The geometry must not retain per-cell element sizes when storage is disabled.
  const auto& rectGridGeom = dataStructure.getDataRefAs<RectGridGeom>(test::k_ImageGeomPath);
  REQUIRE_FALSE(rectGridGeom.getElementSizesId().has_value());
  REQUIRE(rectGridGeom.getElementSizes() == nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_rect_grid.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Valid: Rectilinear Grid with Element Size", "[SimplnxCore][ComputeFeatureSizes]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::CreateRectGridDataStructure();

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(true));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  test::ValidateRectGridDataStructure(dataStructure);

  // The geometry must retain per-cell element sizes when storage is enabled.
  const auto& rectGridGeom = dataStructure.getDataRefAs<RectGridGeom>(test::k_ImageGeomPath);
  REQUIRE(rectGridGeom.getElementSizesId().has_value());
  REQUIRE(rectGridGeom.getElementSizes() != nullptr);

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/valid_rect_grid_w_element_sizes.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Invalid: Execution Failure", "[SimplnxCore][ComputeFeatureSizes]")
{
  // Both the in-core (Direct) and out-of-core (Scanline) paths must surface the same execution error.
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  DataStructure dataStructure = test::Create3DImageDataStructure();
  auto& featureIds = dataStructure.getDataRefAs<Int32ArrayType>(test::k_FeatureIdsPath);

  featureIds.setValue(61, 10);

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  }

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/invalid_execution.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Invalid: Preflight Failure", "[SimplnxCore][ComputeFeatureSizes]")
{
  DataStructure dataStructure = test::Create3DImageDataStructure();
  auto& imageGeom = dataStructure.getDataRefAs<ImageGeom>(test::k_ImageGeomPath);

  // A one-dimensional X extent is invalid for this filter.
  imageGeom.setDimensions(SizeVec3Type{std::array<usize, 3>{5, 1, 1}});
  {
    auto resizeResult = dataStructure.getDataRefAs<AttributeMatrix>(test::k_CellAMPath).resizeTuples({1, 1, 5});
    SIMPLNX_RESULT_REQUIRE_VALID(resizeResult);
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    CHECK(preflightResult.output_actions.errors()[0].code == -74770);
    CHECK(preflightResult.output_actions.errors()[0].message.find("requires at least 2 valid dimensions") != std::string::npos);
    CHECK(preflightResult.output_actions.errors()[0].message.find("Two or more 1's") != std::string::npos);
  }

  // A one-dimensional Y extent is invalid for this filter.
  imageGeom.setDimensions(SizeVec3Type{std::array<usize, 3>{1, 5, 1}});
  {
    auto resizeResult = dataStructure.getDataRefAs<AttributeMatrix>(test::k_CellAMPath).resizeTuples({1, 5, 1});
    SIMPLNX_RESULT_REQUIRE_VALID(resizeResult);
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    CHECK(preflightResult.output_actions.errors()[0].code == -74770);
    CHECK(preflightResult.output_actions.errors()[0].message.find("requires at least 2 valid dimensions") != std::string::npos);
    CHECK(preflightResult.output_actions.errors()[0].message.find("Two or more 1's") != std::string::npos);
  }

  // A one-dimensional Z extent is invalid for this filter.
  imageGeom.setDimensions(SizeVec3Type{std::array<usize, 3>{1, 1, 5}});
  {
    auto resizeResult = dataStructure.getDataRefAs<AttributeMatrix>(test::k_CellAMPath).resizeTuples({5, 1, 1});
    SIMPLNX_RESULT_REQUIRE_VALID(resizeResult);
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    CHECK(preflightResult.output_actions.errors()[0].code == -74770);
    CHECK(preflightResult.output_actions.errors()[0].message.find("requires at least 2 valid dimensions") != std::string::npos);
    CHECK(preflightResult.output_actions.errors()[0].message.find("Two or more 1's") != std::string::npos);
  }

  // A single-cell geometry is also invalid for this filter.
  imageGeom.setDimensions(SizeVec3Type{std::array<usize, 3>{1, 1, 1}});
  {
    auto resizeResult = dataStructure.getDataRefAs<AttributeMatrix>(test::k_CellAMPath).resizeTuples({1, 1, 1});
    SIMPLNX_RESULT_REQUIRE_VALID(resizeResult);
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(test::k_ImageGeomPath));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(test::k_FeatureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(test::k_FeatureAMPath));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(test::k_VolumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(test::k_EquivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(test::k_NumElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(preflightResult.output_actions);
    REQUIRE(preflightResult.output_actions.errors().size() == 1);
    CHECK(preflightResult.output_actions.errors()[0].code == -74770);
    CHECK(preflightResult.output_actions.errors()[0].message.find("requires at least 2 valid dimensions") != std::string::npos);
    CHECK(preflightResult.output_actions.errors()[0].message.find("Two or more 1's") != std::string::npos);
  }

  // The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/invalid_preflight.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Legacy: Small IN100 Test", "[SimplnxCore][ComputeFeatureSizes]")
{
  unit_test::LoadPlugins();
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  CAPTURE(scenario);
  unit_test::AlgorithmTestScope scope(scenario);

  const nx::core::unit_test::TestFileSentinel testDataSentinel(nx::core::unit_test::k_TestFilesDir, "6_6_stats_test_v2.tar.gz", "6_6_stats_test_v2.dream3d");

  // Load the Small IN100 input before feature-size calculation.
  auto baseDataFilePath = fs::path(fmt::format("{}/6_6_stats_test_v2.dream3d", unit_test::k_TestFilesDir));
  DataStructure dataStructure = unit_test::LoadDataStructure(baseDataFilePath);
  DataPath smallIn100Group({constants::k_DataContainer});
  DataPath cellDataPath = smallIn100Group.createChildPath(constants::k_CellData);
  DataPath cellPhasesPath = cellDataPath.createChildPath(constants::k_Phases);
  DataPath featureIdsPath = cellDataPath.createChildPath(constants::k_FeatureIds);
  DataPath featureGroup = smallIn100Group.createChildPath(constants::k_CellFeatureData);
  std::string volumesName = "computed_volumes";
  std::string numElementsName = "computed_NumElements";
  std::string equivalentDiametersName = "computed_EquivalentDiameters";

  std::vector<std::string> featureNames = {legacy_test::k_Volumes, legacy_test::k_EquivalentDiameters, constants::k_NumElements};

  {
    ComputeFeatureSizesFilter filter;
    Arguments args;

    args.insert(ComputeFeatureSizesFilter::k_GeometryPath_Key, std::make_any<DataPath>(smallIn100Group));
    args.insert(ComputeFeatureSizesFilter::k_SaveElementSizes_Key, std::make_any<bool>(false));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(featureIdsPath));
    args.insert(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(featureGroup));
    args.insert(ComputeFeatureSizesFilter::k_VolumesName_Key, std::make_any<std::string>(volumesName));
    args.insert(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key, std::make_any<std::string>(equivalentDiametersName));
    args.insert(ComputeFeatureSizesFilter::k_NumElementsName_Key, std::make_any<std::string>(numElementsName));
    auto preflightResult = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
    auto executeResult = scope.executeFilter(filter, dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  }

  // Compare each generated feature array with its exemplar array.
  {
    DataPath exemplaryDataPath = featureGroup.createChildPath(legacy_test::k_Volumes);
    unit_test::CompareArrays<float32>(dataStructure, exemplaryDataPath, featureGroup.createChildPath(volumesName));
  }

  {
    DataPath exemplaryDataPath = featureGroup.createChildPath(legacy_test::k_EquivalentDiameters);
    unit_test::CompareArrays<float32>(dataStructure, exemplaryDataPath, featureGroup.createChildPath(equivalentDiametersName));
  }

  {
    DataPath exemplaryDataPath = featureGroup.createChildPath(constants::k_NumElements);
    unit_test::CompareArrays<int32>(dataStructure, exemplaryDataPath, featureGroup.createChildPath(numElementsName));
  }

// The optional output supports manual inspection of the feature-size arrays.
#ifdef SIMPLNX_WRITE_TEST_OUTPUT
  unit_test::WriteTestDataStructure(dataStructure, fs::path(fmt::format("{}/calculate_feature_sizes/legacy_test.dream3d", unit_test::k_BinaryTestOutputDir)));
#endif

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("SimplnxCore::ComputeFeatureSizesFilter: SIMPL Backwards Compatibility", "[SimplnxCore][ComputeFeatureSizesFilter][BackwardsCompatibility]")
{
  const auto version = GENERATE(as<std::string>{}, "6_4", "6_5");
  CAPTURE(version);
  const fs::path fixturePath = fs::path(nx::core::unit_test::k_SourceDir.view()) / "test" / "simpl_conversion" / version / "ComputeFeatureSizesFilter.json";
  const auto args = unit_test::LoadSIMPLConversionArguments(fixturePath, FilterTraits<ComputeFeatureSizesFilter>::uuid);
  CHECK(args.value<bool>(ComputeFeatureSizesFilter::k_SaveElementSizes_Key) == true);
  CHECK(args.value<DataPath>(ComputeFeatureSizesFilter::k_GeometryPath_Key) == DataPath({"DataContainer"}));
  CHECK(args.value<DataPath>(ComputeFeatureSizesFilter::k_CellFeatureIdsArrayPath_Key) == DataPath({"DataContainer", "CellData", "TestArray"}));
  CHECK(args.value<DataPath>(ComputeFeatureSizesFilter::k_CellFeatureAttributeMatrixPath_Key) == DataPath({"DataContainer", "CellData"}));
  CHECK(args.value<std::string>(ComputeFeatureSizesFilter::k_EquivalentDiametersName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeFeatureSizesFilter::k_NumElementsName_Key) == "TestName");
  CHECK(args.value<std::string>(ComputeFeatureSizesFilter::k_VolumesName_Key) == "TestName");
}

TEST_CASE("SimplnxCore::ComputeFeatureSizes: Geometry cell tuple count", "[SimplnxCore][ComputeFeatureSizes][TupleCount]")
{
  using FilterType = ComputeFeatureSizesFilter;
  DataStructure dataStructure;
  const bool useRectGrid = GENERATE(false, true);
  CAPTURE(useRectGrid);
  IGridGeometry* gridGeomPtr = nullptr;
  if(useRectGrid)
  {
    gridGeomPtr = RectGridGeom::Create(dataStructure, "Grid");
  }
  else
  {
    gridGeomPtr = ImageGeom::Create(dataStructure, "Grid");
  }
  unit_test::SetGridDimensionsAndCellData(gridGeomPtr, {4, 3, 1}, {1, 3, 4});

  // Equal counts remain valid in another Attribute Matrix with a different tuple shape.
  const usize tuples = GENERATE(usize{0}, usize{11}, usize{12}, usize{13});
  CAPTURE(tuples);
  const auto inputPath = unit_test::CreateCellTupleCountInput<int32>(dataStructure, {tuples}, 0);

  FilterType filter;
  Arguments args;
  args.insertOrAssign(FilterType::k_GeometryPath_Key, std::make_any<DataPath>(DataPath({"Grid"})));
  args.insertOrAssign(FilterType::k_CellFeatureIdsArrayPath_Key, std::make_any<DataPath>(inputPath));
  auto* featureAMPtr = AttributeMatrix::Create(dataStructure, "Feature Data", ShapeType{2}, gridGeomPtr->getId());
  REQUIRE(featureAMPtr != nullptr);
  args.insertOrAssign(FilterType::k_CellFeatureAttributeMatrixPath_Key, std::make_any<DataPath>(DataPath({"Grid", "Feature Data"})));

  const auto result = filter.preflight(dataStructure, args);
  if(tuples == 12)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result.output_actions);
  }
  else
  {
    unit_test::RequireCellTupleCountError(result.output_actions, -74771, inputPath, tuples, "'Grid' has 12 cells");
  }
}
