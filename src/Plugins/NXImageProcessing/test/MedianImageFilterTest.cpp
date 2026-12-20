#include "ItkGoldenTestUtils.hpp"

#include "NXImageProcessing/Filters/MedianImageFilter.hpp"
#include "UnaryFilterTestUtils.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Parameters/VectorParameter.hpp"
#include "simplnx/Utilities/ImageProcessing/BoxNeighborhoodEngine.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <limits>
#include <vector>

using namespace nx::core;

namespace
{
template <class T>
class OutOfCoreTransferCountingDataStore : public DataStore<T>
{
public:
  using DataStore<T>::DataStore;

  IDataStore::StoreType getStoreType() const override
  {
    return IDataStore::StoreType::OutOfCore;
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    m_MaxReadValues = std::max(m_MaxReadValues, buffer.size());
    m_ReadCount++;
    return DataStore<T>::copyIntoBuffer(startIndex, buffer);
  }

  Result<> copyFromBuffer(usize startIndex, nonstd::span<const T> buffer) override
  {
    m_MaxWriteValues = std::max(m_MaxWriteValues, buffer.size());
    m_WrittenValues += buffer.size();
    return DataStore<T>::copyFromBuffer(startIndex, buffer);
  }

  usize maxReadValues() const noexcept
  {
    return m_MaxReadValues;
  }

  usize maxWriteValues() const noexcept
  {
    return m_MaxWriteValues;
  }

  usize writtenValues() const noexcept
  {
    return m_WrittenValues;
  }

  usize readCount() const noexcept
  {
    return m_ReadCount;
  }

private:
  mutable usize m_MaxReadValues = 0;
  usize m_MaxWriteValues = 0;
  usize m_WrittenValues = 0;
  mutable usize m_ReadCount = 0;
};

template <class T>
class CancelAfterReadDataStore : public OutOfCoreTransferCountingDataStore<T>
{
public:
  CancelAfterReadDataStore(const ShapeType& tupleShape, const ShapeType& componentShape, T initialValue, std::atomic_bool& shouldCancel)
  : OutOfCoreTransferCountingDataStore<T>(tupleShape, componentShape, initialValue)
  , m_ShouldCancel(shouldCancel)
  {
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<T> buffer) const override
  {
    Result<> result = OutOfCoreTransferCountingDataStore<T>::copyIntoBuffer(startIndex, buffer);
    if(result.valid())
    {
      m_ShouldCancel = true;
    }
    return result;
  }

private:
  std::atomic_bool& m_ShouldCancel;
};

template <class T>
std::vector<T> BoxMedian2DOracle(const std::vector<T>& input, usize dimX, usize dimY, const std::array<usize, 3>& radius)
{
  const usize neighborhoodSize = (2 * radius[0] + 1) * (2 * radius[1] + 1) * (2 * radius[2] + 1);
  std::vector<T> output(input.size());
  std::vector<T> scratch(neighborhoodSize);
  for(usize y = 0; y < dimY; ++y)
  {
    for(usize x = 0; x < dimX; ++x)
    {
      usize index = 0;
      for(usize dz = 0; dz <= 2 * radius[2]; ++dz)
      {
        static_cast<void>(dz);
        for(usize dy = 0; dy <= 2 * radius[1]; ++dy)
        {
          const usize neighborY = image_processing::detail::ClampCoord(static_cast<int64>(y) - static_cast<int64>(radius[1]) + static_cast<int64>(dy), dimY);
          for(usize dx = 0; dx <= 2 * radius[0]; ++dx)
          {
            const usize neighborX = image_processing::detail::ClampCoord(static_cast<int64>(x) - static_cast<int64>(radius[0]) + static_cast<int64>(dx), dimX);
            scratch[index++] = input[neighborY * dimX + neighborX];
          }
        }
      }
      auto middle = scratch.begin() + scratch.size() / 2;
      std::nth_element(scratch.begin(), middle, scratch.end());
      output[y * dimX + x] = *middle;
    }
  }
  return output;
}

constexpr usize k_MedianTestDimX = 9;
constexpr usize k_MedianTestDimY = 7;
constexpr usize k_MedianTestValues = k_MedianTestDimX * k_MedianTestDimY;
constexpr std::array<usize, 3> k_MedianTestRadius = {2, 1, 1};
constexpr usize k_MedianTestNeighborhoodValues = 45;

std::vector<int32> MakeMedianTestInput()
{
  std::vector<int32> input(k_MedianTestValues);
  for(usize y = 0; y < k_MedianTestDimY; ++y)
  {
    for(usize x = 0; x < k_MedianTestDimX; ++x)
    {
      input[y * k_MedianTestDimX + x] = static_cast<int32>((x * 17 + y * 11 + x * y * 3) % 67) - 31;
    }
  }
  return input;
}
} // namespace

TEST_CASE("NXImageProcessing::BoxNeighborhoodEngine: validates stores and cancellation", "[NXImageProcessing][MedianImageFilter][BoxNeighborhoodEngine]")
{
  const auto median = [](nonstd::span<int32> values) {
    auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
  };
  std::atomic_bool shouldCancel{false};

  SECTION("rejects zero dimensions")
  {
    DataStore<int32> inputStore(ShapeType{1}, ShapeType{1}, 0);
    DataStore<int32> outputStore(ShapeType{1}, ShapeType{1}, 0);
    const Result<> result = image_processing::ApplyBoxNeighborhood(inputStore, outputStore, SizeVec3Type{0, 1, 1}, std::array<usize, 3>{1, 1, 1}, median, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -8610);
  }

  SECTION("rejects mismatched stores")
  {
    DataStore<int32> shortStore(ShapeType{63}, ShapeType{1}, 0);
    DataStore<int32> fullStore(ShapeType{64}, ShapeType{1}, 0);
    Result<> result = image_processing::ApplyBoxNeighborhood(shortStore, fullStore, SizeVec3Type{4, 4, 4}, std::array<usize, 3>{1, 1, 1}, median, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -8613);

    result = image_processing::ApplyBoxNeighborhood(fullStore, shortStore, SizeVec3Type{4, 4, 4}, std::array<usize, 3>{1, 1, 1}, median, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE(result.errors().front().code == -8614);
  }

  SECTION("pre-cancel preserves output")
  {
    constexpr int32 k_Poison = -12345;
    DataStore<int32> inputStore(ShapeType{4, 4, 4}, ShapeType{1}, 1);
    DataStore<int32> outputStore(ShapeType{4, 4, 4}, ShapeType{1}, k_Poison);
    shouldCancel = true;
    const Result<> result = image_processing::ApplyBoxNeighborhood(inputStore, outputStore, SizeVec3Type{4, 4, 4}, std::array<usize, 3>{1, 1, 1}, median, shouldCancel, {});
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    for(const int32 value : outputStore)
    {
      REQUIRE(value == k_Poison);
    }
  }
}

TEST_CASE("NXImageProcessing::BoxNeighborhoodEngine: bounded 2D blocks and tiles preserve median transfers", "[NXImageProcessing][MedianImageFilter][BoxNeighborhoodEngine]")
{
  const usize workerCount = image_processing::detail::BoxNeighborhood2DWorkerCount();
  const usize workerScratchBytes = k_MedianTestNeighborhoodValues * sizeof(int32) * workerCount;
  const std::vector<int32> input = MakeMedianTestInput();
  const std::vector<int32> expected = BoxMedian2DOracle(input, k_MedianTestDimX, k_MedianTestDimY, k_MedianTestRadius);
  const auto median = [](nonstd::span<int32> values) {
    auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
  };

  struct TransferCase
  {
    const char* label;
    usize buffer_bytes;
    bool full_width;
    usize core_rows;
    usize core_columns;
    usize maximum_read_values;
    usize maximum_write_values;
  };
  const std::array<TransferCase, 2> transferCases = {
      {{.label = "full-width row blocks", .buffer_bytes = 216, .full_width = true, .core_rows = 2, .core_columns = 9, .maximum_read_values = 36, .maximum_write_values = 18},
       {.label = "overwide X tiles", .buffer_bytes = 80, .full_width = false, .core_rows = 1, .core_columns = 2, .maximum_read_values = 6, .maximum_write_values = 2}}};

  for(const TransferCase& transferCase : transferCases)
  {
    DYNAMIC_SECTION(transferCase.label)
    {
      const usize targetBytes = transferCase.buffer_bytes + workerScratchBytes;
      const auto planResult =
          image_processing::detail::CreateBoxNeighborhood2DPlan(k_MedianTestDimX, k_MedianTestDimY, k_MedianTestRadius[0], k_MedianTestRadius[1], sizeof(int32), targetBytes, workerScratchBytes);
      SIMPLNX_RESULT_REQUIRE_VALID(planResult);
      const auto& plan = planResult.value();
      REQUIRE(plan.full_width == transferCase.full_width);
      REQUIRE(plan.core_rows == transferCase.core_rows);
      REQUIRE(plan.core_columns == transferCase.core_columns);
      REQUIRE(plan.resident_bytes == targetBytes);

      OutOfCoreTransferCountingDataStore<int32> inputStore(ShapeType{1, k_MedianTestDimY, k_MedianTestDimX}, ShapeType{1}, int32{0});
      OutOfCoreTransferCountingDataStore<int32> outputStore(ShapeType{1, k_MedianTestDimY, k_MedianTestDimX}, ShapeType{1}, int32{0});
      for(usize index = 0; index < input.size(); ++index)
      {
        inputStore.setValue(index, input[index]);
      }

      std::atomic_bool shouldCancel{false};
      Result<> applyResult =
          image_processing::ApplyBoxNeighborhood(inputStore, outputStore, SizeVec3Type{k_MedianTestDimX, k_MedianTestDimY, 1}, k_MedianTestRadius, median, shouldCancel, {}, targetBytes);
      SIMPLNX_RESULT_REQUIRE_VALID(applyResult);

      std::vector<int32> actual(k_MedianTestValues);
      Result<> copyIntoBufferResult = outputStore.copyIntoBuffer(0, nonstd::span<int32>(actual.data(), actual.size()));
      SIMPLNX_RESULT_REQUIRE_VALID(copyIntoBufferResult);
      REQUIRE(actual == expected);
      CAPTURE(inputStore.maxReadValues(), outputStore.maxWriteValues(), outputStore.writtenValues());
      REQUIRE(inputStore.maxReadValues() == transferCase.maximum_read_values);
      REQUIRE(outputStore.maxWriteValues() == transferCase.maximum_write_values);
      REQUIRE(outputStore.writtenValues() == k_MedianTestValues);
    }
  }

  auto equalScratchPlanResult =
      image_processing::detail::CreateBoxNeighborhood2DPlan(k_MedianTestDimX, k_MedianTestDimY, k_MedianTestRadius[0], k_MedianTestRadius[1], sizeof(int32), workerScratchBytes, workerScratchBytes);
  SIMPLNX_RESULT_REQUIRE_INVALID(equalScratchPlanResult);
  auto overflowDimPlanResult = image_processing::detail::CreateBoxNeighborhood2DPlan(std::numeric_limits<usize>::max(), k_MedianTestDimY, k_MedianTestRadius[0], k_MedianTestRadius[1], sizeof(int32),
                                                                                     216 + workerScratchBytes, workerScratchBytes);
  SIMPLNX_RESULT_REQUIRE_INVALID(overflowDimPlanResult);
}

TEST_CASE("NXImageProcessing::BoxNeighborhoodEngine: bounded 2D cancellation after input preserves output", "[NXImageProcessing][MedianImageFilter][BoxNeighborhoodEngine]")
{
  constexpr int32 k_Poison = 73;
  const std::vector<int32> input = MakeMedianTestInput();
  const auto median = [](nonstd::span<int32> values) {
    auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
  };
  std::atomic_bool shouldCancel{false};
  CancelAfterReadDataStore<int32> inputStore(ShapeType{1, k_MedianTestDimY, k_MedianTestDimX}, ShapeType{1}, int32{0}, shouldCancel);
  OutOfCoreTransferCountingDataStore<int32> outputStore(ShapeType{1, k_MedianTestDimY, k_MedianTestDimX}, ShapeType{1}, k_Poison);
  for(usize index = 0; index < input.size(); ++index)
  {
    inputStore.setValue(index, input[index]);
  }

  const usize workerCount = image_processing::detail::BoxNeighborhood2DWorkerCount();
  const usize workerScratchBytes = k_MedianTestNeighborhoodValues * sizeof(int32) * workerCount;
  const usize targetBytes = 216 + workerScratchBytes;
  Result<> applyResult =
      image_processing::ApplyBoxNeighborhood(inputStore, outputStore, SizeVec3Type{k_MedianTestDimX, k_MedianTestDimY, 1}, k_MedianTestRadius, median, shouldCancel, {}, targetBytes);
  SIMPLNX_RESULT_REQUIRE_VALID(applyResult);
  REQUIRE(shouldCancel);
  REQUIRE(inputStore.readCount() == 1);
  REQUIRE(outputStore.writtenValues() == 0);
  for(const int32 value : outputStore)
  {
    REQUIRE(value == k_Poison);
  }
}

namespace
{
// -----------------------------------------------------------------------------
// Shared body for the two ITK-sourced real-image md5 golden cases below. Mirrors
// ITKImageProcessing/test/ITKMedianImageTest.cpp exactly: read RA-Short.nrrd (int16) through OUR ITK-free reader, run
// OUR MedianImageFilter with the ITK case's radius (unset -> default {1,1,1} for "defaults"; {2,3,0} for "by23"),
// then apply the plan's md5-validity-first procedure (Sec.4): our ITK-free output's md5 must EQUAL ITK's committed
// hash. If it matches as-committed the durable golden is confirmed byte-for-byte (no re-freeze needed).
// -----------------------------------------------------------------------------
void RunMedianItkGolden(std::optional<std::vector<uint32>> radius, const std::string& committedMd5)
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  const DataPath geom({"Image Geometry"});
  const DataPath cellData = geom.createChildPath("CellData");
  const DataPath input = cellData.createChildPath("Input");
  const DataPath output = cellData.createChildPath("Output");

  // --- read input through OUR ITK-free reader ---
  DataStructure dataStructure;
  const auto readInput = ip_golden::ReadInputImage(dataStructure, ip_golden::InputPath("RA-Short.nrrd"), geom, "CellData", "Input");
  SIMPLNX_RESULT_REQUIRE_VALID(readInput);

  // --- run OUR filter with the ITK case's radius ---
  Arguments args;
  args.insertOrAssign(MedianImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(geom));
  args.insertOrAssign(MedianImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(input));
  args.insertOrAssign(MedianImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  if(radius.has_value())
  {
    args.insertOrAssign(MedianImageFilter::k_Radius_Key, std::make_any<VectorUInt32ParameterType::ValueType>(*radius));
  }
  MedianImageFilter filter;
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);

  // --- DURABLE golden: md5-validity-first (plan Sec.4): our output's md5 must equal ITK's committed hash. ---
  const std::string ourMd5 = ip_golden::ComputeMd5Hash(dataStructure, output);
  INFO(fmt::format("Median md5: ours='{}' committed='{}'", ourMd5, committedMd5));
  REQUIRE(ourMd5 == committedMd5);

  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

// -----------------------------------------------------------------------------
// ITK-sourced real-image md5 golden -- "defaults" case: RA-Short.nrrd, radius default {1,1,1}. Duplicates
// ITKMedianImageTest.cpp(defaults): the output md5 must equal the committed hash.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MedianImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][MedianImageFilter]")
{
  RunMedianItkGolden(/*radius=*/std::nullopt, "cbc59611297961dea9f872282534f3df");
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image md5 golden -- "by23" case: RA-Short.nrrd, radius {2,3,0}. Duplicates
// ITKMedianImageTest.cpp(by23).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::MedianImageFilter: ITK real-image golden (by23)", "[NXImageProcessing][ItkGolden][MedianImageFilter]")
{
  RunMedianItkGolden(/*radius=*/std::vector<uint32>{2, 3, 0}, "4afeba184100773dc279a776b1ae493b");
}

TEST_CASE("NXImageProcessing::MedianImageFilter: preflight rejects a non-scalar input", "[NXImageProcessing][MedianImageFilter]")
{
  ip_test::RequirePreflightRejectsNonScalarInput<MedianImageFilter, float32>();
}
