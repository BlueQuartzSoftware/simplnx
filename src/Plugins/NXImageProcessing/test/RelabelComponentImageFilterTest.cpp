#include "ItkGoldenTestUtils.hpp"

#include "NXImageProcessing/utils/ImageFilterExecutorDetail.hpp"
#include "NXImageProcessing/utils/ImageFilterExecutors.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/RelabelComponentImageFilter.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingFilterUtilities.hpp"

#include <catch2/catch.hpp>

#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using RcFilterType = RelabelComponentImageFilter;

template <class T>
class RelabelTransferCountingStore : public DataStore<T>
{
public:
  struct Transfer
  {
    usize start = 0;
    usize count = 0;
  };

  using DataStore<T>::DataStore;

  RelabelTransferCountingStore(const ShapeType& tupleShape, const ShapeType& componentShape, T initialValue, std::optional<ShapeType> chunkShape = {},
                               IDataStore::StoreType storeType = IDataStore::StoreType::OutOfCore)
  : DataStore<T>(tupleShape, componentShape, initialValue)
  , m_ChunkShape(std::move(chunkShape))
  , m_StoreType(storeType)
  {
  }

  IDataStore::StoreType getStoreType() const override
  {
    return m_StoreType;
  }

  std::optional<ShapeType> getChunkShape() const override
  {
    return m_ChunkShape;
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    ++m_ReadCount;
    m_ReadValues += buffer.size();
    return DataStore<T>::copyIntoBuffer(startIndex, buffer);
  }

  Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    ++m_WriteCount;
    m_WrittenValues += buffer.size();
    m_Writes.push_back({startIndex, buffer.size()});
    return DataStore<T>::copyFromBuffer(startIndex, buffer);
  }

  [[nodiscard]] usize readCount() const noexcept
  {
    return m_ReadCount;
  }

  [[nodiscard]] usize writeCount() const noexcept
  {
    return m_WriteCount;
  }

  [[nodiscard]] usize readValues() const noexcept
  {
    return m_ReadValues;
  }

  [[nodiscard]] usize writtenValues() const noexcept
  {
    return m_WrittenValues;
  }

  [[nodiscard]] const std::vector<Transfer>& writes() const noexcept
  {
    return m_Writes;
  }

private:
  std::optional<ShapeType> m_ChunkShape;
  IDataStore::StoreType m_StoreType = IDataStore::StoreType::OutOfCore;
  mutable usize m_ReadCount = 0;
  mutable usize m_ReadValues = 0;
  usize m_WriteCount = 0;
  usize m_WrittenValues = 0;
  std::vector<Transfer> m_Writes;
};

class CacheBudgetSentinel
{
public:
  explicit CacheBudgetSentinel(uint64 budgetBytes)
  : m_Manager(CacheMemoryBudgetManager::Instance())
  , m_PreviousBudget(m_Manager.budgetBytes())
  {
    m_Manager.setBudgetBytes(budgetBytes);
  }

  ~CacheBudgetSentinel()
  {
    m_Manager.setBudgetBytes(m_PreviousBudget);
  }

  CacheBudgetSentinel(const CacheBudgetSentinel&) = delete;
  CacheBudgetSentinel& operator=(const CacheBudgetSentinel&) = delete;

private:
  CacheMemoryBudgetManager& m_Manager;
  uint64 m_PreviousBudget = 0;
};

// Sets the geometry, input, and output keys plus MinimumObjectSize and SortByObjectSize on the Arguments. The helper
// runs preflight and execute, and requires that both steps succeed.
void RunRelabel(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, uint64 minimumObjectSize, bool sortByObjectSize, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(RcFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(RcFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(RcFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(RcFilterType::k_MinimumObjectSize_Key, std::make_any<uint64>(minimumObjectSize));
  args.insertOrAssign(RcFilterType::k_SortByObjectSize_Key, std::make_any<bool>(sortByObjectSize));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

// A deterministic PRE-LABELED field with FOUR components under NON-CONSECUTIVE, UNSORTED original labels (2, 5, 8,
// 9) and, critically, a SIZE TIE between labels 2 and 8 (3 voxels each) -- std::sort is not stable, so
// itkRelabelComponentImageFilter.hxx's comparator tie-break ("equal size -> ascending original label") is the ONLY
// thing that makes the sorted order deterministic, and a field with no size ties would never actually exercise
// that tie-break clause. Sizes: label 5 -> 6 (largest), label 2 -> 3, label 8 -> 3 (tied with label 2), label 9 ->
// 1 (smallest, dropped when MinimumObjectSize > 1). RelabelComponent does not perform connectivity analysis (see
// itkRelabelComponentImageFilter.hxx::ParallelComputeLabels -- it only tallies pixel counts per label value), so
// the voxels of one label need not be spatially contiguous; the 6-voxel component's last voxel is placed on a
// second z-plane for dimZ>1 to also exercise the 3D case's raster layout. Every value fits in EVERY integer type
// incl. int8/uint8. Requires dimX>=10, dimY>=8, and (for dimZ>1) dimZ>=2.
template <class T>
std::vector<T> MakeLabeledField(usize dimX, usize dimY, usize dimZ)
{
  std::vector<T> v(dimX * dimY * dimZ, T{0});
  auto set = [&](usize x, usize y, usize z, T label) {
    if(x < dimX && y < dimY && z < dimZ)
    {
      v[rt::FlatIndex(x, y, z, dimX, dimY)] = label;
    }
  };

  // Label 5: 6 voxels -- the LARGEST component (first under size-descending sort).
  set(1, 1, 0, T{5});
  set(2, 1, 0, T{5});
  set(1, 2, 0, T{5});
  set(2, 2, 0, T{5});
  set(1, 3, 0, T{5});
  set(2, 3, dimZ > 1 ? 1 : 0, T{5});
  // Label 2: 3 voxels -- TIED in size with label 8 (ascending-label tie-break picks this one first when sorted).
  set(6, 1, 0, T{2});
  set(6, 2, 0, T{2});
  set(6, 3, 0, T{2});
  // Label 8: 3 voxels -- TIED in size with label 2 (higher original label, so sorts AFTER label 2 on a tie).
  set(6, 5, 0, T{8});
  set(6, 6, 0, T{8});
  set(6, 7, 0, T{8});
  // Label 9: 1 voxel -- the SMALLEST component (dropped when MinimumObjectSize > 1).
  set(9, 1, 0, T{9});
  return v;
}
} // namespace

// -----------------------------------------------------------------------------
// (1) Preflight guards: a multi-component input is rejected; a non-integer (float32) input is
//     rejected (IntegerOnly); a valid integer scalar input produces a SameAsInputType output array.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: preflight guards", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("multi-component rejected")
  {
    DataStructure dataStructure;
    const DataPath scalarPath = rt::BuildImageFromPattern<int32>(dataStructure, 6, 6, 1, std::vector<int32>(36, 0));
    const DataPath vecPath({"Image Geometry", "CellData", "Vec"});
    auto vecStore = data_store_utilities::CreateDataStore<int32>(dataStructure, vecPath, {1, 6, 6}, {3});
    const auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(DataPath({"Image Geometry", "CellData"}));
    DataArray<int32>::Create(dataStructure, "Vec", vecStore, cellAM.getId());
    const DataPath geomPath = vecPath.getParent().getParent();
    RcFilterType filter;
    Arguments args;
    args.insertOrAssign(RcFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(RcFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(RcFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(RcFilterType::k_MinimumObjectSize_Key, std::make_any<uint64>(uint64{0}));
    args.insertOrAssign(RcFilterType::k_SortByObjectSize_Key, std::make_any<bool>(true));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  SECTION("float input rejected")
  {
    DataStructure dataStructure;
    const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, 6, 6, 1, std::vector<float32>(36, 1.0f));
    const DataPath geomPath = inputPath.getParent().getParent();
    RcFilterType filter;
    Arguments args;
    args.insertOrAssign(RcFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(RcFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
    args.insertOrAssign(RcFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(RcFilterType::k_MinimumObjectSize_Key, std::make_any<uint64>(uint64{0}));
    args.insertOrAssign(RcFilterType::k_SortByObjectSize_Key, std::make_any<bool>(true));
    const auto result = filter.preflight(dataStructure, args);
    REQUIRE(result.output_actions.invalid()); // float32 is not an IntegerOnly type
  }
  SECTION("scalar integer input creates a SameAsInputType output")
  {
    DataStructure dataStructure;
    const std::vector<uint8> field = MakeLabeledField<uint8>(12, 12, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 12, 12, 1, field);
    RcFilterType filter;
    RunRelabel(filter, dataStructure, inputPath, /*minimumObjectSize=*/0, /*sortByObjectSize=*/true);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::uint8);
  }
}

// -----------------------------------------------------------------------------
// (2) Execute-time overflow guard: when the number of surviving components (>= MinimumObjectSize) exceeds the
//     output label type's maximum, ExecuteRelabelComponentImageFilter cannot assign a distinct consecutive label to
//     every survivor and returns k_RelabelComponentTooManyObjects (-8590). int8 (max label 127) is the ONLY integer
//     type that can actually trigger this at the filter level, because it is the only type whose count of distinct
//     non-zero label values (255) exceeds its own max (a uint8 image can hold at most 255 distinct labels, never
//     > 255). 130 distinct single-voxel labels (> 127) => assigning the 128th survivor overflows. Preflight passes;
//     the error only surfaces at execute (the survivor count is data-dependent, discovered mid-stream).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: too-many-objects overflow (int8)", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 20;
  constexpr usize k_Dy = 10;
  constexpr usize k_Dz = 1;          // 200 voxels -- room for 130 single-voxel labels + background
  constexpr usize k_NumLabels = 130; // > max<int8> (127): the 128th surviving label overflows
  static_assert(k_NumLabels <= k_Dx * k_Dy * k_Dz, "field must hold every distinct label voxel");
  std::vector<int8> field(k_Dx * k_Dy * k_Dz, int8{0});
  for(usize i = 0; i < k_NumLabels; ++i)
  {
    // 130 DISTINCT non-zero int8 labels: 1..127, then -1,-2,-3 (all representable, none equal to the background 0).
    const int labelValue = (i < 127) ? static_cast<int>(i) + 1 : 126 - static_cast<int>(i);
    field[i] = static_cast<int8>(labelValue);
  }

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int8>(dataStructure, k_Dx, k_Dy, k_Dz, field);

  RcFilterType filter;
  Arguments args;
  args.insertOrAssign(RcFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(DataPath({"Image Geometry"})));
  args.insertOrAssign(RcFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(RcFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(RcFilterType::k_MinimumObjectSize_Key, std::make_any<uint64>(uint64{0})); // keep every label (nothing dropped)
  args.insertOrAssign(RcFilterType::k_SortByObjectSize_Key, std::make_any<bool>(false));

  const auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions); // the overflow is only detectable at execute
  const auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(executeResult.result);
  REQUIRE(executeResult.result.errors().front().code == nx::core::image_processing::k_RelabelComponentTooManyObjects);
}

// -----------------------------------------------------------------------------
// (3) A request cancelled before execution must not replace or partially overwrite the caller-provided output.
//     Exercise both the narrow dense-label path and the wider sparse-label path directly so this contract is not
//     hidden by the filter's output-creation action.
// -----------------------------------------------------------------------------
TEMPLATE_TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: pre-cancel preserves output", "[NXImageProcessing][RelabelComponentImageFilter]", uint8, int32)
{
  using T = TestType;
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 12;
  constexpr usize k_Dy = 12;
  constexpr usize k_Dz = 4;
  constexpr T k_Poison = static_cast<T>(42);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<T>(dataStructure, k_Dx, k_Dy, k_Dz, MakeLabeledField<T>(k_Dx, k_Dy, k_Dz));
  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  auto outputStore = data_store_utilities::CreateDataStore<T>(dataStructure, outputPath, {k_Dz, k_Dy, k_Dx}, {1});
  const auto& cellAM = dataStructure.getDataRefAs<AttributeMatrix>(outputPath.getParent());
  auto* outputArrayPtr = DataArray<T>::Create(dataStructure, outputPath.getTargetName(), outputStore, cellAM.getId());
  REQUIRE(outputArrayPtr != nullptr);
  outputArrayPtr->getDataStoreRef().fill(k_Poison);

  std::atomic_bool shouldCancel = true;
  const Result<> result = image_processing::ExecuteRelabelComponentImageFilter(dataStructure, inputPath, outputPath, /*minimumObjectSize=*/0, /*sortByObjectSize=*/true, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  for(const T value : outputArrayPtr->getDataStoreRef())
  {
    REQUIRE(value == k_Poison);
  }
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: bounded OOC staging reads each input value twice", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  constexpr usize k_DimX = 12;
  constexpr usize k_DimY = 12;
  constexpr usize k_DimZ = 4;
  constexpr usize k_CacheBudgetBytes = 4096;
  constexpr usize k_WorkingBytes = k_CacheBudgetBytes / 4;
  constexpr usize k_StagingValues = k_WorkingBytes / sizeof(int32);
  static_assert(k_StagingValues > 0);

  const std::vector<int32> input = MakeLabeledField<int32>(k_DimX, k_DimY, k_DimZ);
  const std::vector<int32> expected = [] {
    std::vector<int32> values(k_DimX * k_DimY * k_DimZ, 0);
    values[rt::FlatIndex(1, 1, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 1, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(1, 2, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 2, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(1, 3, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 3, 1, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(6, 1, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 2, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 3, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 5, 0, k_DimX, k_DimY)] = 3;
    values[rt::FlatIndex(6, 6, 0, k_DimX, k_DimY)] = 3;
    values[rt::FlatIndex(6, 7, 0, k_DimX, k_DimY)] = 3;
    return values;
  }();
  CacheBudgetSentinel budgetSentinel(k_CacheBudgetBytes);

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_DimX, k_DimY, k_DimZ, input);
  auto& inputArray = dataStructure.getDataRefAs<DataArray<int32>>(inputPath);
  auto inputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 0);
  Result<> copyFromBufferResult = inputStore->copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  Result<> setStoreResult = inputArray.setDataStore(inputStore);
  SIMPLNX_RESULT_REQUIRE_VALID(setStoreResult);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& cellAttributeMatrix = dataStructure.getDataRefAs<AttributeMatrix>(outputPath.getParent());
  auto outputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 0);
  auto* outputArrayPtr = DataArray<int32>::Create(dataStructure, outputPath.getTargetName(), outputStore, cellAttributeMatrix.getId());
  REQUIRE(outputArrayPtr != nullptr);

  std::atomic_bool shouldCancel{false};
  Result<> executeResult = image_processing::ExecuteRelabelComponentImageFilter(dataStructure, inputPath, outputPath, /*minimumObjectSize=*/2, /*sortByObjectSize=*/true, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);

  REQUIRE(inputStore->readValues() == 2 * input.size());
  REQUIRE(inputStore->readCount() == 2 * ((input.size() + k_StagingValues - 1) / k_StagingValues));
  REQUIRE(outputStore->writtenValues() == input.size());
  REQUIRE(outputStore->writeCount() == (input.size() + k_StagingValues - 1) / k_StagingValues);

  std::vector<int32> actual(expected.size());
  Result<> copyIntoBufferResult = outputStore->copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == expected);
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: OOC staging aligns complete output slabs", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  const ShapeType tupleShape{4, 12, 12};
  const auto slabPlan = image_processing::detail::CreateRelabelChunkSlabPlan(tupleShape, ShapeType{1, 12, 12}, /*numValues=*/576, sizeof(int32));
  REQUIRE(slabPlan.has_value());
  REQUIRE(slabPlan->slab_values == 144);
  REQUIRE(slabPlan->slab_bytes == 144 * sizeof(int32));
  REQUIRE(image_processing::detail::SelectRelabelStagingValues(/*numValues=*/576, /*grantedBytes=*/1024, sizeof(int32), slabPlan) == 144);
  REQUIRE(image_processing::detail::SelectRelabelStagingValues(/*numValues=*/576, /*grantedBytes=*/575, sizeof(int32), slabPlan) == 143);
  REQUIRE_FALSE(image_processing::detail::CreateRelabelChunkSlabPlan(tupleShape, ShapeType{0, 12, 12}, /*numValues=*/576, sizeof(int32)).has_value());
  REQUIRE_FALSE(image_processing::detail::CreateRelabelChunkSlabPlan(tupleShape, ShapeType{5, 12, 12}, /*numValues=*/576, sizeof(int32)).has_value());
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: resident spans avoid staging transfers", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  constexpr usize k_DimX = 12;
  constexpr usize k_DimY = 12;
  constexpr usize k_DimZ = 4;
  const std::vector<int32> input = MakeLabeledField<int32>(k_DimX, k_DimY, k_DimZ);

  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_DimX, k_DimY, k_DimZ, input);
  auto& inputArray = dataStructure.getDataRefAs<DataArray<int32>>(inputPath);
  auto inputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 0, std::nullopt, IDataStore::StoreType::InMemory);
  Result<> copyFromBufferResult = inputStore->copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  Result<> setStoreResult = inputArray.setDataStore(inputStore);
  SIMPLNX_RESULT_REQUIRE_VALID(setStoreResult);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& cellAttributeMatrix = dataStructure.getDataRefAs<AttributeMatrix>(outputPath.getParent());
  auto outputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 73, std::nullopt, IDataStore::StoreType::InMemory);
  auto* outputArrayPtr = DataArray<int32>::Create(dataStructure, outputPath.getTargetName(), outputStore, cellAttributeMatrix.getId());
  REQUIRE(outputArrayPtr != nullptr);

  std::atomic_bool shouldCancel{false};
  Result<> executeResult = image_processing::ExecuteRelabelComponentImageFilter(dataStructure, inputPath, outputPath, /*minimumObjectSize=*/2, /*sortByObjectSize=*/true, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult);

  REQUIRE(inputStore->readValues() == 0);
  REQUIRE(outputStore->writtenValues() == 0);
  REQUIRE(&dataStructure.getDataRefAs<DataArray<int32>>(outputPath).getDataStoreRef() == outputStore.get());

  const std::vector<int32> expected = [] {
    std::vector<int32> values(k_DimX * k_DimY * k_DimZ, 0);
    values[rt::FlatIndex(1, 1, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 1, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(1, 2, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 2, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(1, 3, 0, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(2, 3, 1, k_DimX, k_DimY)] = 1;
    values[rt::FlatIndex(6, 1, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 2, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 3, 0, k_DimX, k_DimY)] = 2;
    values[rt::FlatIndex(6, 5, 0, k_DimX, k_DimY)] = 3;
    values[rt::FlatIndex(6, 6, 0, k_DimX, k_DimY)] = 3;
    values[rt::FlatIndex(6, 7, 0, k_DimX, k_DimY)] = 3;
    return values;
  }();
  std::vector<int32> actual(expected.size());
  Result<> copyIntoBufferResult = dataStructure.getDataRefAs<DataArray<int32>>(outputPath).getDataStoreRef().copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
  REQUIRE(actual == expected);
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: an undersized OOC working-memory grant reports the actual values", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  constexpr usize k_DimX = 12;
  constexpr usize k_DimY = 12;
  constexpr usize k_DimZ = 4;
  constexpr uint64 k_CacheBudgetBytes = sizeof(int32) - 1;
  CacheBudgetSentinel budgetSentinel(k_CacheBudgetBytes);

  DataStructure dataStructure;
  const std::vector<int32> input = MakeLabeledField<int32>(k_DimX, k_DimY, k_DimZ);
  const DataPath inputPath = rt::BuildImageFromPattern<int32>(dataStructure, k_DimX, k_DimY, k_DimZ, input);
  auto& inputArray = dataStructure.getDataRefAs<DataArray<int32>>(inputPath);
  auto inputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 0);
  Result<> copyFromBufferResult = inputStore->copyFromBuffer(0, nonstd::span<const int32>(input.data(), input.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(copyFromBufferResult);
  Result<> setStoreResult = inputArray.setDataStore(inputStore);
  SIMPLNX_RESULT_REQUIRE_VALID(setStoreResult);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  const auto& cellAttributeMatrix = dataStructure.getDataRefAs<AttributeMatrix>(outputPath.getParent());
  auto outputStore = std::make_shared<RelabelTransferCountingStore<int32>>(inputArray.getTupleShape(), inputArray.getComponentShape(), 73);
  auto* outputArrayPtr = DataArray<int32>::Create(dataStructure, outputPath.getTargetName(), outputStore, cellAttributeMatrix.getId());
  REQUIRE(outputArrayPtr != nullptr);

  std::atomic_bool shouldCancel{false};
  const Result<> result = image_processing::ExecuteRelabelComponentImageFilter(dataStructure, inputPath, outputPath, /*minimumObjectSize=*/2, /*sortByObjectSize=*/true, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE(result.errors().front().code == image_processing::detail::k_RelabelComponentInsufficientWorkingMemory);
  REQUIRE(result.errors().front().message.find(inputPath.toString()) != std::string::npos);
  REQUIRE(result.errors().front().message.find("granted bytes: 0") != std::string::npos);
  REQUIRE(outputStore->writtenValues() == 0);
}

// -----------------------------------------------------------------------------
// (4) FromSIMPLJson: MinimumObjectSize (uint64), SortByObjectSize (bool), and the geometry/array/name DataPaths.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: FromSIMPLJson", "[NXImageProcessing][RelabelComponentImageFilter]")
{
  const nlohmann::json json = {
      {"MinimumObjectSize", 5},
      {"SortByObjectSize", false},
      {"SelectedCellArrayPath", {{"Data Container Name", "ImageDC"}, {"Attribute Matrix Name", "CellAM"}, {"Data Array Name", "InArray"}}},
      {"NewCellArrayName", "RelabelOut"},
  };
  const Result<Arguments> result = RelabelComponentImageFilter::FromSIMPLJson(json);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  const Arguments& args = result.value();
  REQUIRE(args.value<uint64>(RcFilterType::k_MinimumObjectSize_Key) == 5u);
  REQUIRE(args.value<bool>(RcFilterType::k_SortByObjectSize_Key) == false);
  REQUIRE(args.value<DataPath>(RcFilterType::k_InputImageGeomPath_Key) == DataPath({"ImageDC"}));
  REQUIRE(args.value<DataPath>(RcFilterType::k_InputImageDataPath_Key) == DataPath({"ImageDC", "CellAM", "InArray"}));
  REQUIRE(args.value<std::string>(RcFilterType::k_OutputImageArrayName_Key) == "RelabelOut");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKRelabelComponentImageTest.cpp on our ITK-free filter. The output is
// SameAsInput (uint8 for these PNG label inputs). The durable golden is an md5 pin. The helper pins ForceInCore.
//   default:    2th_cthead1.png, defaults (SortByObjectSize true, MinimumObjectSize 0).
//   no_sorting: simple-label-d.png, SortByObjectSize = false.
//   no_sorting2: simple-label-d.png, SortByObjectSize = false AND MinimumObjectSize = 140.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: ITK real-image golden (default)", "[NXImageProcessing][ItkGolden][RelabelComponentImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<RelabelComponentImageFilter>("2th_cthead1.png", "58af064e929f08f9d5bacc8be44ed92e");
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: ITK real-image golden (no_sorting)", "[NXImageProcessing][ItkGolden][RelabelComponentImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<RelabelComponentImageFilter>("simple-label-d.png", "0231da8387aa665ddff9c2645e71f213",
                                                                 [](Arguments& args) { args.insertOrAssign(RelabelComponentImageFilter::k_SortByObjectSize_Key, std::make_any<bool>(false)); });
}

TEST_CASE("NXImageProcessing::RelabelComponentImageFilter: ITK real-image golden (no_sorting2)", "[NXImageProcessing][ItkGolden][RelabelComponentImageFilter]")
{
  rt::RunReconstructionMd5ItkGolden<RelabelComponentImageFilter>("simple-label-d.png", "4c81464832a0270041334abd744b94b0", [](Arguments& args) {
    args.insertOrAssign(RelabelComponentImageFilter::k_SortByObjectSize_Key, std::make_any<bool>(false));
    args.insertOrAssign(RelabelComponentImageFilter::k_MinimumObjectSize_Key, std::make_any<uint64>(140));
  });
}
