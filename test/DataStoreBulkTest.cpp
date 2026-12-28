#include "simplnx/Common/BoundedRead.hpp"
#include "simplnx/Common/Extent.hpp"
#include "simplnx/Common/ScopeGuard.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/EmptyDataStore.hpp"
#include "simplnx/DataStructure/IDataStoreWritePreparation.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/CacheMemoryBudgetManager.hpp"
#include "simplnx/Utilities/ChunkAlignedTransfer.hpp"
#include "simplnx/Utilities/Parsing/HDF5/ParallelChunkCodec.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <limits>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;

namespace
{
constexpr int32 k_ExtentReadFailure = -91010;
constexpr int32 k_SourceReadFailure = -91011;
constexpr int32 k_DestinationWriteFailure = -91012;
constexpr int32 k_ExtentWarningCode = -91013;

constexpr int32 k_PreparationProbeWarning = -91014;
constexpr int32 k_PreparationProbeError = -91015;

/**
 * @class WritePreparationProbe
 * @brief Supplies a known preparation result to verify helper dispatch and diagnostic forwarding.
 */
class WritePreparationProbe final : public DataStore<int32>, public IDataStoreWritePreparation
{
public:
  explicit WritePreparationProbe(Result<> preparationResult)
  : DataStore<int32>(ShapeType{1}, ShapeType{1}, 0)
  , m_PreparationResult(std::move(preparationResult))
  {
  }

  ~WritePreparationProbe() noexcept override = default;
  WritePreparationProbe(const WritePreparationProbe&) = delete;
  WritePreparationProbe(WritePreparationProbe&&) = delete;
  WritePreparationProbe& operator=(const WritePreparationProbe&) = delete;
  WritePreparationProbe& operator=(WritePreparationProbe&&) = delete;

  Result<> prepareForWrite() override
  {
    return m_PreparationResult;
  }

private:
  const Result<> m_PreparationResult;
};

class TrackingDataStore final : public DataStore<int32>
{
public:
  using DataStore<int32>::DataStore;

  mutable usize m_bulk_read_calls = 0;
  usize m_bulk_write_calls = 0;
  mutable usize m_extent_read_calls = 0;
  mutable usize m_max_read_values = 0;
  usize m_max_write_values = 0;
  std::optional<usize> m_fail_bulk_read_call;
  std::optional<usize> m_fail_bulk_write_call;
  std::optional<usize> m_fail_extent_read_call;
  bool m_add_extent_warning = false;

  [[nodiscard]] Result<> copyIntoBuffer(usize startIndex, nonstd::span<int32> buffer) const override
  {
    ++m_bulk_read_calls;
    m_max_read_values = (std::max)(m_max_read_values, buffer.size());
    if(m_fail_bulk_read_call == m_bulk_read_calls)
    {
      return MakeErrorResult(k_SourceReadFailure, "TrackingDataStore injected source bulk-read failure.");
    }
    return DataStore<int32>::copyIntoBuffer(startIndex, buffer);
  }

  [[nodiscard]] Result<> copyFromBuffer(usize startIndex, nonstd::span<const int32> buffer) override
  {
    ++m_bulk_write_calls;
    m_max_write_values = (std::max)(m_max_write_values, buffer.size());
    if(m_fail_bulk_write_call == m_bulk_write_calls)
    {
      return MakeErrorResult(k_DestinationWriteFailure, "TrackingDataStore injected destination bulk-write failure.");
    }
    return DataStore<int32>::copyFromBuffer(startIndex, buffer);
  }

  [[nodiscard]] Result<> readExtentIntoBuffer(const Extent& extent, nonstd::span<int32> destination) const override
  {
    ++m_extent_read_calls;
    if(m_fail_extent_read_call == m_extent_read_calls)
    {
      return MakeErrorResult(k_ExtentReadFailure, "TrackingDataStore injected extent read failure.");
    }

    Result<> result = DataStore<int32>::readExtentIntoBuffer(extent, destination);
    if(result.valid() && m_add_extent_warning)
    {
      result.warnings().push_back(Warning{.code = k_ExtentWarningCode, .message = "TrackingDataStore extent-read warning."});
    }
    return result;
  }
};

void RequireErrorCode(const Result<>& result, int32 errorCode)
{
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors()[0].code == errorCode);
}

template <typename T>
void RequireAllValues(const T* values, usize count, T expectedValue)
{
  REQUIRE(std::all_of(values, values + count, [expectedValue](T value) { return value == expectedValue; }));
}

std::vector<int32> Expected3DExtentValues(const Extent& extent, const ShapeType& tupleShape, usize numComponents)
{
  std::vector<int32> values;
  for(uint64 z = extent.min[0]; z <= extent.max[0]; z += extent.stride[0])
  {
    for(uint64 y = extent.min[1]; y <= extent.max[1]; y += extent.stride[1])
    {
      for(uint64 x = extent.min[2]; x <= extent.max[2]; x += extent.stride[2])
      {
        const usize tupleIndex = static_cast<usize>((z * tupleShape[1] + y) * tupleShape[2] + x);
        for(usize component = 0; component < numComponents; ++component)
        {
          values.push_back(static_cast<int32>(tupleIndex * 10 + component));
        }
      }
    }
  }
  return values;
}

void FillTupleValues(DataStore<int32>& store)
{
  for(usize tupleIndex = 0; tupleIndex < store.getNumberOfTuples(); ++tupleIndex)
  {
    for(usize component = 0; component < store.getNumberOfComponents(); ++component)
    {
      store.setValue(tupleIndex * store.getNumberOfComponents() + component, static_cast<int32>(tupleIndex * 10 + component));
    }
  }
}
} // namespace

TEST_CASE("DataStore write preparation is an optional capability on the destination", "[simplnx][DataStore][StoreWritePreparation]")
{
  SECTION("A store without preparation succeeds")
  {
    DataStore<int32> ordinary(ShapeType{1}, ShapeType{1}, 0);
    const auto result = PrepareStoreForWrite(ordinary);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().empty());
  }

  SECTION("A participating store forwards a successful warning")
  {
    WritePreparationProbe participating(MakeWarningVoidResult(k_PreparationProbeWarning, "Preparation probe called."));
    const auto result = PrepareStoreForWrite(participating);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings().front().code == k_PreparationProbeWarning);
  }

  SECTION("A participating store forwards failure and its warning")
  {
    auto failure = MakeErrorResult(k_PreparationProbeError, "Preparation probe failed.");
    failure.warnings().push_back(Warning{.code = k_PreparationProbeWarning, .message = "Preparation probe called."});
    WritePreparationProbe participating(std::move(failure));
    const auto result = PrepareStoreForWrite(participating);
    RequireErrorCode(result, k_PreparationProbeError);
    REQUIRE(result.warnings().size() == 1);
    REQUIRE(result.warnings().front().code == k_PreparationProbeWarning);
  }
}

TEMPLATE_TEST_CASE("DataStore bulk transfers validate ranges for resident scalar and boolean stores", "[simplnx][DataStore][DataStoreBulk]", int32, bool)
{
  DataStore<TestType> store(ShapeType{4}, ShapeType{2}, TestType{});
  for(usize valueIndex = 0; valueIndex < store.getSize(); ++valueIndex)
  {
    if constexpr(std::is_same_v<TestType, bool>)
    {
      store.setValue(valueIndex, (valueIndex % 2) == 0);
    }
    else
    {
      store.setValue(valueIndex, static_cast<TestType>(valueIndex * 10));
    }
  }

  std::array<TestType, 3> readValues = {TestType{}, TestType{}, TestType{}};
  REQUIRE(store.copyIntoBuffer(2, nonstd::span<TestType>(readValues.data(), readValues.size())).valid());
  if constexpr(std::is_same_v<TestType, bool>)
  {
    REQUIRE(readValues == std::array<bool, 3>{true, false, true});
  }
  else
  {
    REQUIRE(readValues == std::array<int32, 3>{20, 30, 40});
  }

  std::array<TestType, 0> emptyValues = {};
  REQUIRE(store.copyIntoBuffer(store.getSize(), nonstd::span<TestType>(emptyValues.data(), emptyValues.size())).valid());
  REQUIRE(store.copyFromBuffer(store.getSize(), nonstd::span<const TestType>(emptyValues.data(), emptyValues.size())).valid());

  const TestType poisonValue = std::is_same_v<TestType, bool> ? true : static_cast<TestType>(-777);
  std::array<TestType, 2> poisonRead = {poisonValue, poisonValue};
  RequireErrorCode(store.copyIntoBuffer(store.getSize() + 1, nonstd::span<TestType>(poisonRead.data(), poisonRead.size())), -6030);
  REQUIRE(poisonRead == std::array<TestType, 2>{poisonValue, poisonValue});
  RequireErrorCode(store.copyIntoBuffer(store.getSize() - 1, nonstd::span<TestType>(poisonRead.data(), poisonRead.size())), -6030);
  REQUIRE(poisonRead == std::array<TestType, 2>{poisonValue, poisonValue});
  RequireErrorCode(store.copyIntoBuffer((std::numeric_limits<usize>::max)(), nonstd::span<TestType>(poisonRead.data(), poisonRead.size())), -6030);
  REQUIRE(poisonRead == std::array<TestType, 2>{poisonValue, poisonValue});

  const std::array<TestType, 2> writeValues = {TestType{}, TestType{}};
  const std::array<TestType, 8> originalValues = {
      store.getValue(0), store.getValue(1), store.getValue(2), store.getValue(3), store.getValue(4), store.getValue(5), store.getValue(6), store.getValue(7),
  };
  RequireErrorCode(store.copyFromBuffer(store.getSize() + 1, nonstd::span<const TestType>(writeValues.data(), writeValues.size())), -6031);
  RequireErrorCode(store.copyFromBuffer(store.getSize() - 1, nonstd::span<const TestType>(writeValues.data(), writeValues.size())), -6031);
  RequireErrorCode(store.copyFromBuffer((std::numeric_limits<usize>::max)(), nonstd::span<const TestType>(writeValues.data(), writeValues.size())), -6031);
  for(usize valueIndex = 0; valueIndex < store.getSize(); ++valueIndex)
  {
    REQUIRE(store.getValue(valueIndex) == originalValues[valueIndex]);
  }
}

TEST_CASE("DataStore extent APIs preserve resident layouts and outside values", "[simplnx][DataStore][DataStoreBulk]")
{
  const ShapeType tupleShape = {2, 3, 4};
  constexpr usize k_NumComponents = 2;
  DataStore<int32> store(tupleShape, ShapeType{k_NumComponents}, 0);
  FillTupleValues(store);

  const Extent contiguousExtent({0, 1, 1}, {1, 2, 3});
  const std::vector<int32> expectedContiguous = Expected3DExtentValues(contiguousExtent, tupleShape, k_NumComponents);
  Result<std::vector<int32>> allocatedResult = store.readExtent(contiguousExtent);
  REQUIRE(allocatedResult.valid());
  REQUIRE(allocatedResult.value() == expectedContiguous);

  std::vector<int32> callerValues(expectedContiguous.size(), -777);
  REQUIRE(store.readExtentIntoBuffer(contiguousExtent, nonstd::span<int32>(callerValues.data(), callerValues.size())).valid());
  REQUIRE(callerValues == expectedContiguous);

  const std::array<Extent, 2> allocatedExtents = {contiguousExtent, Extent({1, 0, 0}, {1, 1, 1})};
  Result<std::vector<std::vector<int32>>> allocatedBatch = store.readExtents(nonstd::span<const Extent>(allocatedExtents.data(), allocatedExtents.size()));
  REQUIRE(allocatedBatch.valid());
  REQUIRE(allocatedBatch.value().size() == allocatedExtents.size());
  REQUIRE(allocatedBatch.value()[0] == expectedContiguous);
  REQUIRE(allocatedBatch.value()[1] == Expected3DExtentValues(allocatedExtents[1], tupleShape, k_NumComponents));

  const Extent xStridedExtent({0, 0, 0}, {1, 2, 3}, {1, 2, 2});
  const std::vector<int32> expectedXStrided = Expected3DExtentValues(xStridedExtent, tupleShape, k_NumComponents);
  std::vector<int32> xStridedValues(expectedXStrided.size(), -777);
  REQUIRE(store.readExtentIntoBuffer(xStridedExtent, nonstd::span<int32>(xStridedValues.data(), xStridedValues.size())).valid());
  REQUIRE(xStridedValues == expectedXStrided);

  DataStore<int32> contiguousWrite(tupleShape, ShapeType{k_NumComponents}, -999);
  std::vector<int32> contiguousInput(expectedContiguous.size());
  for(usize valueIndex = 0; valueIndex < contiguousInput.size(); ++valueIndex)
  {
    contiguousInput[valueIndex] = static_cast<int32>(1000 + valueIndex);
  }
  REQUIRE(contiguousWrite.writeExtent(contiguousExtent, nonstd::span<const int32>(contiguousInput.data(), contiguousInput.size())).valid());
  for(usize tupleIndex = 0; tupleIndex < contiguousWrite.getNumberOfTuples(); ++tupleIndex)
  {
    const bool inExtent = tupleIndex / 12 <= 1 && tupleIndex % 12 / 4 >= 1 && tupleIndex % 4 >= 1;
    for(usize component = 0; component < k_NumComponents; ++component)
    {
      const usize valueIndex = tupleIndex * k_NumComponents + component;
      if(inExtent)
      {
        const usize outputTuple = ((tupleIndex / 12) * 2 + (tupleIndex % 12 / 4 - 1)) * 3 + (tupleIndex % 4 - 1);
        REQUIRE(contiguousWrite.getValue(valueIndex) == contiguousInput[outputTuple * k_NumComponents + component]);
      }
      else
      {
        REQUIRE(contiguousWrite.getValue(valueIndex) == -999);
      }
    }
  }

  DataStore<int32> stridedWrite(tupleShape, ShapeType{k_NumComponents}, -999);
  std::vector<int32> stridedInput(expectedXStrided.size());
  for(usize valueIndex = 0; valueIndex < stridedInput.size(); ++valueIndex)
  {
    stridedInput[valueIndex] = static_cast<int32>(2000 + valueIndex);
  }
  REQUIRE(stridedWrite.writeExtent(xStridedExtent, nonstd::span<const int32>(stridedInput.data(), stridedInput.size())).valid());
  for(usize tupleIndex = 0; tupleIndex < stridedWrite.getNumberOfTuples(); ++tupleIndex)
  {
    const usize z = tupleIndex / 12;
    const usize y = tupleIndex % 12 / 4;
    const usize x = tupleIndex % 4;
    const bool inExtent = y % 2 == 0 && x % 2 == 0;
    for(usize component = 0; component < k_NumComponents; ++component)
    {
      const usize valueIndex = tupleIndex * k_NumComponents + component;
      if(inExtent)
      {
        const usize outputTuple = (z * 2 + y / 2) * 2 + x / 2;
        REQUIRE(stridedWrite.getValue(valueIndex) == stridedInput[outputTuple * k_NumComponents + component]);
      }
      else
      {
        REQUIRE(stridedWrite.getValue(valueIndex) == -999);
      }
    }
  }

  DataStore<int32> oneDimensional(ShapeType{5}, ShapeType{k_NumComponents}, 0);
  FillTupleValues(oneDimensional);
  const Extent oneDimensionalExtent({1}, {4}, {2});
  std::array<int32, 4> oneDimensionalValues = {-777, -777, -777, -777};
  REQUIRE(oneDimensional.readExtentIntoBuffer(oneDimensionalExtent, nonstd::span<int32>(oneDimensionalValues.data(), oneDimensionalValues.size())).valid());
  REQUIRE(oneDimensionalValues == std::array<int32, 4>{10, 11, 30, 31});

  DataStore<bool> booleanStore(ShapeType{1, 2, 4}, ShapeType{2}, false);
  for(usize valueIndex = 0; valueIndex < booleanStore.getSize(); ++valueIndex)
  {
    booleanStore.setValue(valueIndex, (valueIndex % 3) == 0);
  }
  const Extent booleanExtent({0, 0, 0}, {0, 1, 3}, {1, 1, 2});
  Result<std::vector<bool>> booleanRead = booleanStore.readExtent(booleanExtent);
  REQUIRE(booleanRead.valid());
  REQUIRE((booleanRead.value() == std::vector<bool>{true, false, false, false, false, true, true, false}));

  const Extent booleanContiguousExtent({0, 0, 0}, {0, 0, 1});
  std::array<bool, 4> booleanContiguousValues = {false, false, false, false};
  REQUIRE(booleanStore.readExtentIntoBuffer(booleanContiguousExtent, nonstd::span<bool>(booleanContiguousValues.data(), booleanContiguousValues.size())).valid());
  REQUIRE(booleanContiguousValues == std::array<bool, 4>{true, false, false, true});

  std::array<bool, 8> booleanXStridedValues = {true, true, true, true, true, true, true, true};
  REQUIRE(booleanStore.readExtentIntoBuffer(booleanExtent, nonstd::span<bool>(booleanXStridedValues.data(), booleanXStridedValues.size())).valid());
  REQUIRE(booleanXStridedValues == std::array<bool, 8>{true, false, false, false, false, true, true, false});

  const std::array<bool, 8> booleanWriteValues = {true, true, false, false, true, false, true, false};
  REQUIRE(booleanStore.writeExtent(booleanExtent, nonstd::span<const bool>(booleanWriteValues.data(), booleanWriteValues.size())).valid());
  for(usize tupleIndex = 0; tupleIndex < booleanStore.getNumberOfTuples(); ++tupleIndex)
  {
    const usize x = tupleIndex % 4;
    const bool written = x == 0 || x == 2;
    for(usize component = 0; component < booleanStore.getNumberOfComponents(); ++component)
    {
      const usize valueIndex = tupleIndex * booleanStore.getNumberOfComponents() + component;
      if(written)
      {
        const usize outputTuple = tupleIndex / 4 * 2 + x / 2;
        REQUIRE(booleanStore.getValue(valueIndex) == booleanWriteValues[outputTuple * 2 + component]);
      }
      else
      {
        REQUIRE(booleanStore.getValue(valueIndex) == ((valueIndex % 3) == 0));
      }
    }
  }
}

TEST_CASE("DataStore extent validation is atomic before backend reads", "[simplnx][DataStore][DataStoreBulk]")
{
  DataStore<int32> store(ShapeType{4}, ShapeType{2}, 0);
  FillTupleValues(store);
  const Extent validExtent({1}, {2});
  Extent zeroStrideExtent({1}, {2});
  zeroStrideExtent.stride[0] = 0;
  Extent reversedExtent({1}, {2});
  reversedExtent.min[0] = 3;
  reversedExtent.max[0] = 2;
  const Extent outOfBoundsExtent({3}, {4});
  const Extent wrongRankExtent({0, 0}, {1, 1});

  std::array<int32, 4> poisonedValues = {-777, -777, -777, -777};
  RequireErrorCode(store.readExtentIntoBuffer(wrongRankExtent, nonstd::span<int32>(poisonedValues.data(), poisonedValues.size())), -6034);
  RequireErrorCode(store.readExtentIntoBuffer(zeroStrideExtent, nonstd::span<int32>(poisonedValues.data(), poisonedValues.size())), -6034);
  RequireErrorCode(store.readExtentIntoBuffer(reversedExtent, nonstd::span<int32>(poisonedValues.data(), poisonedValues.size())), -6034);
  RequireErrorCode(store.readExtentIntoBuffer(outOfBoundsExtent, nonstd::span<int32>(poisonedValues.data(), poisonedValues.size())), -6034);
  RequireErrorCode(store.readExtentIntoBuffer(validExtent, nonstd::span<int32>(poisonedValues.data(), poisonedValues.size() - 1)), -6034);
  REQUIRE(poisonedValues == std::array<int32, 4>{-777, -777, -777, -777});

  const std::array<int32, 3> shortWriteValues = {1, 2, 3};
  RequireErrorCode(store.writeExtent(validExtent, nonstd::span<const int32>(shortWriteValues.data(), shortWriteValues.size())), -6034);
  RequireErrorCode(store.writeExtent(wrongRankExtent, nonstd::span<const int32>(shortWriteValues.data(), shortWriteValues.size())), -6034);
  RequireErrorCode(store.writeExtent(zeroStrideExtent, nonstd::span<const int32>(shortWriteValues.data(), shortWriteValues.size())), -6034);
  RequireErrorCode(store.writeExtent(reversedExtent, nonstd::span<const int32>(shortWriteValues.data(), shortWriteValues.size())), -6034);
  RequireErrorCode(store.writeExtent(outOfBoundsExtent, nonstd::span<const int32>(shortWriteValues.data(), shortWriteValues.size())), -6034);
  for(usize tupleIndex = 0; tupleIndex < store.getNumberOfTuples(); ++tupleIndex)
  {
    REQUIRE(store.getValue(tupleIndex * 2) == static_cast<int32>(tupleIndex * 10));
    REQUIRE(store.getValue(tupleIndex * 2 + 1) == static_cast<int32>(tupleIndex * 10 + 1));
  }
  DataStore<int32> unsupportedRankStore(ShapeType{2, 2}, ShapeType{1}, -999);
  const std::array<int32, 4> twoDimensionalWriteValues = {1, 2, 3, 4};
  RequireErrorCode(unsupportedRankStore.writeExtent(Extent({0, 0}, {1, 1}), nonstd::span<const int32>(twoDimensionalWriteValues.data(), twoDimensionalWriteValues.size())), -6037);
  RequireAllValues(unsupportedRankStore.data(), unsupportedRankStore.getSize(), -999);

  std::array<Extent, 2> batchExtents = {validExtent, outOfBoundsExtent};
  std::array<int32, 4> firstDestination = {-777, -777, -777, -777};
  std::array<int32, 4> secondDestination = {-777, -777, -777, -777};
  std::array<nonstd::span<int32>, 2> destinations = {
      nonstd::span<int32>(firstDestination.data(), firstDestination.size()),
      nonstd::span<int32>(secondDestination.data(), secondDestination.size()),
  };
  RequireErrorCode(store.readExtentsIntoBuffers(nonstd::span<const Extent>(batchExtents.data(), batchExtents.size()), nonstd::span<nonstd::span<int32>>(destinations.data(), destinations.size())),
                   -6034);
  REQUIRE(firstDestination == std::array<int32, 4>{-777, -777, -777, -777});
  REQUIRE(secondDestination == std::array<int32, 4>{-777, -777, -777, -777});

  REQUIRE(store.readExtentsIntoBuffers({}, {}).valid());

  TrackingDataStore trackingStore(ShapeType{4}, ShapeType{2}, 0);
  FillTupleValues(trackingStore);
  trackingStore.m_add_extent_warning = true;
  const std::array<Extent, 3> warningExtents = {Extent({0}, {0}), Extent({1}, {1}), Extent({2}, {2})};
  std::array<int32, 2> firstWarningDestination = {-777, -777};
  std::array<int32, 2> secondWarningDestination = {-777, -777};
  std::array<int32, 2> thirdWarningDestination = {-777, -777};
  std::array<nonstd::span<int32>, 3> warningDestinations = {
      nonstd::span<int32>(firstWarningDestination.data(), firstWarningDestination.size()),
      nonstd::span<int32>(secondWarningDestination.data(), secondWarningDestination.size()),
      nonstd::span<int32>(thirdWarningDestination.data(), thirdWarningDestination.size()),
  };
  Result<> warningResult = trackingStore.readExtentsIntoBuffers(nonstd::span<const Extent>(warningExtents.data(), warningExtents.size()),
                                                                nonstd::span<nonstd::span<int32>>(warningDestinations.data(), warningDestinations.size()));
  REQUIRE(warningResult.valid());
  REQUIRE(warningResult.warnings().size() == warningExtents.size());
  REQUIRE(std::all_of(warningResult.warnings().begin(), warningResult.warnings().end(), [](const Warning& warning) { return warning.code == k_ExtentWarningCode; }));
  REQUIRE(firstWarningDestination == std::array<int32, 2>{0, 1});
  REQUIRE(secondWarningDestination == std::array<int32, 2>{10, 11});
  REQUIRE(thirdWarningDestination == std::array<int32, 2>{20, 21});

  trackingStore.m_extent_read_calls = 0;
  trackingStore.m_fail_extent_read_call = 2;
  firstWarningDestination.fill(-777);
  secondWarningDestination.fill(-777);
  thirdWarningDestination.fill(-777);
  Result<> backendFailure = trackingStore.readExtentsIntoBuffers(nonstd::span<const Extent>(warningExtents.data(), warningExtents.size()),
                                                                 nonstd::span<nonstd::span<int32>>(warningDestinations.data(), warningDestinations.size()));
  RequireErrorCode(backendFailure, k_ExtentReadFailure);
  REQUIRE(backendFailure.warnings().size() == 1);
  REQUIRE(backendFailure.warnings()[0].code == k_ExtentWarningCode);
  REQUIRE(trackingStore.m_extent_read_calls == 2);
  REQUIRE(firstWarningDestination == std::array<int32, 2>{0, 1});
  REQUIRE(secondWarningDestination == std::array<int32, 2>{-777, -777});
  REQUIRE(thirdWarningDestination == std::array<int32, 2>{-777, -777});
}

TEST_CASE("DataStore copyFrom uses bounded pages and propagates page-two failures", "[simplnx][DataStore][DataStoreBulk]")
{
  constexpr usize k_PageElements = 1024ULL * 1024 / sizeof(int32);
  constexpr usize k_Components = 2;
  constexpr usize k_TuplesPerPage = k_PageElements / k_Components;
  constexpr usize k_TuplesToCopy = 2 * k_TuplesPerPage + 7;
  constexpr usize k_SourceTupleOffset = 3;
  constexpr usize k_DestinationTupleOffset = 5;
  constexpr int32 k_DestinationPoison = -777;
  constexpr usize k_SourceTuples = k_SourceTupleOffset + k_TuplesToCopy + 2;
  constexpr usize k_DestinationTuples = k_DestinationTupleOffset + k_TuplesToCopy + 3;
  constexpr usize k_CopyElements = k_TuplesToCopy * k_Components;
  constexpr usize k_SourceStart = k_SourceTupleOffset * k_Components;
  constexpr usize k_DestinationStart = k_DestinationTupleOffset * k_Components;

  TrackingDataStore source(ShapeType{k_SourceTuples}, ShapeType{k_Components}, 0);
  TrackingDataStore destination(ShapeType{k_DestinationTuples}, ShapeType{k_Components}, k_DestinationPoison);
  for(usize valueIndex = 0; valueIndex < source.getSize(); ++valueIndex)
  {
    source.setValue(valueIndex, static_cast<int32>(valueIndex * 3 + 1));
  }

  REQUIRE(destination.copyFrom(k_DestinationTupleOffset, source, k_SourceTupleOffset, k_TuplesToCopy).valid());
  REQUIRE(source.m_bulk_read_calls == 3);
  REQUIRE(destination.m_bulk_write_calls == 3);
  REQUIRE(source.m_max_read_values == k_PageElements);
  REQUIRE(destination.m_max_write_values == k_PageElements);
  REQUIRE(std::equal(source.data() + k_SourceStart, source.data() + k_SourceStart + k_CopyElements, destination.data() + k_DestinationStart));
  RequireAllValues(destination.data(), k_DestinationStart, k_DestinationPoison);
  RequireAllValues(destination.data() + k_DestinationStart + k_CopyElements, destination.getSize() - k_DestinationStart - k_CopyElements, k_DestinationPoison);

  DataStore<bool> boolSource(ShapeType{8}, ShapeType{2}, false);
  DataStore<bool> boolDestination(ShapeType{10}, ShapeType{2}, true);
  for(usize valueIndex = 0; valueIndex < boolSource.getSize(); ++valueIndex)
  {
    boolSource.setValue(valueIndex, (valueIndex % 3) == 0);
  }
  REQUIRE(boolDestination.copyFrom(1, boolSource, 2, 4).valid());
  for(usize valueIndex = 0; valueIndex < 8; ++valueIndex)
  {
    REQUIRE(boolDestination.getValue(2 + valueIndex) == boolSource.getValue(4 + valueIndex));
  }
  REQUIRE(boolDestination.getValue(0));
  REQUIRE(boolDestination.getValue(1));
  REQUIRE(boolDestination.getValue(10));
  REQUIRE(boolDestination.getValue(11));

  TrackingDataStore sourceFailure(ShapeType{k_SourceTuples}, ShapeType{k_Components}, 0);
  TrackingDataStore destinationAfterSourceFailure(ShapeType{k_DestinationTuples}, ShapeType{k_Components}, k_DestinationPoison);
  for(usize valueIndex = 0; valueIndex < sourceFailure.getSize(); ++valueIndex)
  {
    sourceFailure.setValue(valueIndex, static_cast<int32>(valueIndex * 3 + 1));
  }
  sourceFailure.m_fail_bulk_read_call = 2;
  RequireErrorCode(destinationAfterSourceFailure.copyFrom(k_DestinationTupleOffset, sourceFailure, k_SourceTupleOffset, k_TuplesToCopy), k_SourceReadFailure);
  REQUIRE(sourceFailure.m_bulk_read_calls == 2);
  REQUIRE(destinationAfterSourceFailure.m_bulk_write_calls == 1);
  REQUIRE(std::equal(sourceFailure.data() + k_SourceStart, sourceFailure.data() + k_SourceStart + k_PageElements, destinationAfterSourceFailure.data() + k_DestinationStart));
  RequireAllValues(destinationAfterSourceFailure.data() + k_DestinationStart + k_PageElements, k_CopyElements - k_PageElements, k_DestinationPoison);

  TrackingDataStore sourceBeforeDestinationFailure(ShapeType{k_SourceTuples}, ShapeType{k_Components}, 0);
  TrackingDataStore destinationFailure(ShapeType{k_DestinationTuples}, ShapeType{k_Components}, k_DestinationPoison);
  for(usize valueIndex = 0; valueIndex < sourceBeforeDestinationFailure.getSize(); ++valueIndex)
  {
    sourceBeforeDestinationFailure.setValue(valueIndex, static_cast<int32>(valueIndex * 3 + 1));
  }
  destinationFailure.m_fail_bulk_write_call = 2;
  RequireErrorCode(destinationFailure.copyFrom(k_DestinationTupleOffset, sourceBeforeDestinationFailure, k_SourceTupleOffset, k_TuplesToCopy), k_DestinationWriteFailure);
  REQUIRE(sourceBeforeDestinationFailure.m_bulk_read_calls == 2);
  REQUIRE(destinationFailure.m_bulk_write_calls == 2);
  REQUIRE(std::equal(sourceBeforeDestinationFailure.data() + k_SourceStart, sourceBeforeDestinationFailure.data() + k_SourceStart + k_PageElements, destinationFailure.data() + k_DestinationStart));
  RequireAllValues(destinationFailure.data() + k_DestinationStart + k_PageElements, k_CopyElements - k_PageElements, k_DestinationPoison);

  DataStore<int32> mismatchedComponents(ShapeType{k_SourceTuples}, ShapeType{1}, 0);
  RequireErrorCode(destination.copyFrom(destination.getNumberOfTuples(), source, 0, 1), -14600);
  RequireErrorCode(destination.copyFrom(0, mismatchedComponents, 0, 1), -14601);
  RequireErrorCode(destination.copyFrom(destination.getNumberOfTuples() - 1, source, 0, 2), -14602);
  RequireErrorCode(destination.copyFrom(0, source, source.getNumberOfTuples() - 1, 2), -14603);
}

TEST_CASE("DataArray deepCopy does not insert a destination after a source bulk-read failure", "[simplnx][DataArray][DataStoreBulk]")
{
  DataStructure dataStructure;
  dataStructure.setFormatResolver(std::make_shared<InMemoryFormatResolver>());
  auto sourceStore = std::make_shared<TrackingDataStore>(ShapeType{4}, ShapeType{2}, 0);
  sourceStore->m_fail_bulk_read_call = 1;
  auto* sourceArrayPtr = DataArray<int32>::Create(dataStructure, "Source", sourceStore);
  REQUIRE(sourceArrayPtr != nullptr);

  const DataPath copyPath({"Copy"});
  REQUIRE(sourceArrayPtr->deepCopy(copyPath, DataObject::CopyMode::Full) == nullptr);
  REQUIRE_FALSE(dataStructure.containsData(copyPath));
  REQUIRE(dataStructure.getDataAs<DataArray<int32>>(copyPath) == nullptr);
  REQUIRE(sourceStore->m_bulk_read_calls == 1);
}

TEST_CASE("DataStore bounded extent validates before writing", "[DataStore][bounded]")
{
  DataStore<int32> store(ShapeType{2, 3}, ShapeType{2}, 0);
  for(usize value = 0; value < 12; ++value)
  {
    store.setValue(value, static_cast<int32>(value));
  }
  const Extent extent({0, 0}, {1, 2}, {1, 2});
  std::vector<int32> destination(8, -99);
  SECTION("strided complete tuples match the independent sequence")
  {
    const auto result = store.readExtentIntoBufferBounded(extent, destination, 0);
    REQUIRE(result.valid());
    REQUIRE(result.value());
    REQUIRE((destination == std::vector<int32>{0, 1, 4, 5, 6, 7, 10, 11}));
  }
  SECTION("mismatched extent vectors are rejected before indexing")
  {
    Extent malformed = extent;
    malformed.max.pop_back();
    const auto result = store.readExtentIntoBufferBounded(malformed, destination, 0);
    REQUIRE(result.invalid());
    REQUIRE(destination == std::vector<int32>(8, -99));
  }
  SECTION("short destination is unchanged on validation failure")
  {
    const auto result = store.readExtentIntoBufferBounded(extent, nonstd::span<int32>(destination.data(), 7), 0);
    REQUIRE(result.invalid());
    REQUIRE(destination == std::vector<int32>(8, -99));
  }
  SECTION("oversized destination is unchanged on validation failure")
  {
    std::array<int32, 9> oversized{};
    oversized.fill(-99);
    const auto result = store.readExtentIntoBufferBounded(extent, oversized, 0);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == bounded_read::InvalidExtent);
    REQUIRE(std::ranges::all_of(oversized, [](int32 value) { return value == -99; }));
  }
  SECTION("zero stride is rejected before division")
  {
    Extent malformed = extent;
    malformed.stride[1] = 0;
    const auto result = store.readExtentIntoBufferBounded(malformed, destination, 0);
    REQUIRE(result.invalid());
    REQUIRE(destination == std::vector<int32>(8, -99));
  }
}

TEST_CASE("Resident bounded reads need zero scratch and preserve the destination tail", "[DataStore][bounded][payload-contract]")
{
  DataStore<int32> store(ShapeType{2, 3}, ShapeType{2}, 0);
  for(usize value = 0; value < 12; ++value)
  {
    store.setValue(value, static_cast<int32>(value));
  }
  std::array<int32, 11> output{};
  output.fill(-99);
  const auto result = store.readExtentIntoBufferBounded(Extent({0, 0}, {1, 2}, {1, 2}), nonstd::span<int32>(output.data(), 8), 0);
  REQUIRE(result.valid());
  REQUIRE(result.value());
  REQUIRE((output == std::array<int32, 11>{0, 1, 4, 5, 6, 7, 10, 11, -99, -99, -99}));
}

TEST_CASE("Bounded diagnostics retain complete long Unicode context", "[DataStore][bounded][payload-contract]")
{
  const std::string context = std::string(700, 'a') + "\xF0\x9F\x8C\x90";
  const std::filesystem::path path(std::u8string(180, u8'p') + u8"\U0001F310.h5");
  const auto result = MakeErrorResult<>(bounded_read::ReadFailure, context + bounded_read::FormatSourceContext(path, context));
  REQUIRE(result.invalid());
  REQUIRE(result.errors().front().code == bounded_read::ReadFailure);
  REQUIRE(result.errors().front().message.starts_with(context));
  REQUIRE(result.errors().front().message.find(context, context.size()) != std::string::npos);
  REQUIRE(result.errors().front().message.find(std::string(180, 'p') + "\xF0\x9F\x8C\x90.h5") != std::string::npos);
}

TEST_CASE("Resident bounded result construction failure preserves the whole caller allocation", "[DataStore][bounded][payload-contract]")
{
  const DataStore<int32> store(ShapeType{2}, ShapeType{1}, 42);
  std::array<int32, 4> output{77, 77, 77, 77};
  const auto sentinel = output;
  uint64 attempts = 0;
  const auto fault = [](void* context, const std::filesystem::path&, std::string_view, hdf5::BoundedFaultPointForTesting point) noexcept {
    if(point != hdf5::BoundedFaultPointForTesting::SuccessResultConstruction)
    {
      return false;
    }
    ++*static_cast<uint64*>(context);
    return true;
  };
  const auto previous = hdf5::SetCodecIoObserverForTesting({.context = &attempts, .callback = nullptr, .bounded_fault = fault});
  auto restore = MakeScopeGuard([&]() noexcept { (void)hdf5::SetCodecIoObserverForTesting(previous); });
  REQUIRE_THROWS_AS(static_cast<void>(store.readExtentIntoBufferBounded(Extent({0}, {1}), nonstd::span<int32>(output.data(), 2), 0)), std::bad_alloc);
  REQUIRE(attempts == 1);
  REQUIRE(output == sentinel);
}

TEST_CASE("Bounded extent arithmetic rejects shape and byte overflow without allocation", "[DataStore][bounded]")
{
  Result<> diagnostic;
  uint64 selected = 0;
  const Extent extent({0, 0}, {0, 0});
  const std::array<uint64, 2> overflowingShape{std::numeric_limits<uint64>::max(), 2};
  REQUIRE(bounded_read::ValidateExtent(extent, overflowingShape, 1, 1, selected, diagnostic, sizeof(uint16)) == bounded_read::Status::Failed);
  REQUIRE(diagnostic.errors().front().code == bounded_read::InvalidExtent);
  const Extent oneDimension({0}, {0});
  const std::array<uint64, 1> byteOverflow{std::numeric_limits<uint64>::max()};
  REQUIRE(bounded_read::ValidateExtent(oneDimension, byteOverflow, 1, 1, selected, diagnostic, sizeof(uint16)) == bounded_read::Status::Failed);
  REQUIRE(diagnostic.errors().front().code == bounded_read::InvalidExtent);
}

TEST_CASE("Bounded diagnostics retain valid Unicode and explicitly escape malformed native units", "[DataStore][bounded]")
{
  const std::string supplementary = "\xF0\x9F\x8C\x90";
#ifdef _WIN32
  const std::filesystem::path path(std::wstring{L'p', wchar_t{0xD83C}, wchar_t{0xDF10}, wchar_t{0xD800}});
  const auto result = MakeErrorResult<>(bounded_read::ReadFailure, "Read failed" + bounded_read::FormatSourceContext(path, "data"));
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors().front().message.find(supplementary) != std::string::npos);
  REQUIRE(result.errors().front().message.find("\\uD800") != std::string::npos);
  REQUIRE(result.errors().front().message.find("malformed units escaped") != std::string::npos);
#else
  const std::filesystem::path path(std::string("p") + supplementary + std::string(1, static_cast<char>(0xFF)));
  const auto result = MakeErrorResult<>(bounded_read::ReadFailure, "Read failed" + bounded_read::FormatSourceContext(path, "data"));
  REQUIRE(result.invalid());
  REQUIRE(result.errors().size() == 1);
  REQUIRE(result.errors().front().message.find(supplementary) != std::string::npos);
  REQUIRE(result.errors().front().message.find("\\xFF") != std::string::npos);
  REQUIRE(result.errors().front().message.find("invalid UTF-8/control bytes escaped") != std::string::npos);
#endif
}

TEST_CASE("Bounded diagnostic source context escapes invalid dataset bytes", "[DataStore][bounded]")
{
  const std::string dataset = std::string("/data\n") + static_cast<char>(0xff) + "\xF0\x9F\x8C\x90";
  const auto context = bounded_read::FormatSourceContext(std::filesystem::path("sample.h5"), dataset);
  REQUIRE(context.find("sample.h5") != std::string::npos);
  REQUIRE(context.find("/data\\x0A\\xFF\xF0\x9F\x8C\x90") != std::string::npos);
}

TEST_CASE("Default bounded store API declines without an allocating fallback", "[DataStore][bounded]")
{
  const auto created = EmptyDataStore<uint16>::Create(ShapeType{1, 2}, ShapeType{1}, "");
  REQUIRE(created.valid());
  REQUIRE(created.value() != nullptr);
  std::array<uint16, 2> destination{77, 88};
  const auto result = created.value()->readExtentIntoBufferBounded(Extent({0, 0}, {0, 1}), destination, 0);
  REQUIRE(result.valid());
  REQUIRE_FALSE(result.value());
  REQUIRE(result.warnings().empty());
  REQUIRE(destination[0] == 77);
  REQUIRE(destination[1] == 88);
}

TEST_CASE("Bounded diagnostics preserve refusal and error codes", "[DataStore][bounded]")
{
  Result<> diagnostic;
  uint64 selected = 0;
  const std::vector<uint64> shape(33, 1);
  const Extent extent(std::vector<uint64>(33, 0), std::vector<uint64>(33, 0));
  REQUIRE(bounded_read::ValidateExtent(extent, shape, 1, 1, selected, diagnostic) == bounded_read::Status::Unavailable);
  const auto refused = ConvertResultTo(std::move(diagnostic), false);
  REQUIRE(refused.valid());
  REQUIRE_FALSE(refused.value());
  REQUIRE(refused.warnings().size() == 1);
  REQUIRE(refused.warnings().front().code == bounded_read::Unsupported);
  REQUIRE(refused.warnings().front().message.find("required=33, available=32") != std::string::npos);
  diagnostic = {};
  REQUIRE(bounded_read::ValidateExtent(Extent({0}, {0}), std::array<uint64, 2>{1, 1}, 1, 1, selected, diagnostic) == bounded_read::Status::Failed);
  const auto failure = ConvertResultTo(std::move(diagnostic), false);
  REQUIRE(failure.invalid());
  REQUIRE(failure.errors().size() == 1);
  REQUIRE(failure.errors().front().code == bounded_read::InvalidExtent);
  REQUIRE(failure.errors().front().message.find("required=2, available=1") != std::string::npos);
}

TEST_CASE("Resident bounded reads retain bool and missing-buffer behavior at zero grant", "[DataStore][bounded]")
{
  SECTION("bool is unsupported before output")
  {
    const DataStore<bool> store(ShapeType{2}, ShapeType{1}, false);
    std::array<bool, 2> output{true, true};
    const auto result = store.readExtentIntoBufferBounded(Extent({0}, {1}), output, 0);
    REQUIRE(result.valid());
    REQUIRE_FALSE(result.value());
    REQUIRE(result.warnings().front().code == bounded_read::Unsupported);
    REQUIRE(output[0]);
    REQUIRE(output[1]);
  }
  SECTION("unallocated store fails before output")
  {
    const DataStore<int32> store(std::unique_ptr<int32[]>{}, ShapeType{1}, ShapeType{1});
    std::array<int32, 1> output{77};
    const auto result = store.readExtentIntoBufferBounded(Extent({0}, {0}), output, 0);
    REQUIRE(result.invalid());
    REQUIRE(result.errors().front().code == bounded_read::ReadFailure);
    REQUIRE(output[0] == 77);
  }
}

namespace
{
/**
 * @struct RecordedTransfer
 * @brief Records the flat element range of one bulk read or write.
 */
struct RecordedTransfer
{
  usize start_index = 0;
  usize value_count = 0;

  bool operator==(const RecordedTransfer&) const = default;
};

/**
 * @class ChunkReportingDataStore
 * @brief Resident store that reports a configurable residency and chunk grid and records every bulk write.
 *
 * The grid can change after the first write.
 */
class ChunkReportingDataStore final : public DataStore<int32>, public IDataStoreWritePreparation
{
public:
  ChunkReportingDataStore(const ShapeType& tupleShape, IDataStore::StoreType storeType, std::optional<ShapeType> chunkShape)
  : DataStore<int32>(tupleShape, ShapeType{2}, 0)
  , m_StoreType(storeType)
  , m_ChunkShape(std::move(chunkShape))
  {
  }

  /**
   * @brief Returns the bulk writes in the order they arrived.
   * @return Recorded writes.
   */
  const std::vector<RecordedTransfer>& writes() const
  {
    return m_Writes;
  }

  /**
   * @brief Returns how often getChunkShape() was called.
   * @return Query count.
   */
  usize chunkShapeQueries() const
  {
    return m_ChunkShapeQueries;
  }

  /**
   * @brief Sets the chunk grid that the store reports after its first bulk write.
   * @param chunkShape Chunk shape that replaces the current one.
   */
  void setChunkShapeAfterFirstWrite(ShapeType chunkShape)
  {
    m_ChunkShapeAfterFirstWrite = std::move(chunkShape);
  }

  IDataStore::StoreType getStoreType() const override
  {
    return m_StoreType;
  }

  std::optional<ShapeType> getChunkShape() const override
  {
    ++m_ChunkShapeQueries;
    return m_ChunkShape;
  }

  void setFailRead(usize transfer)
  {
    m_FailRead = transfer;
  }
  void setFailWrite(usize transfer)
  {
    m_FailWrite = transfer;
  }
  void setPreparation(Result<> result)
  {
    m_Preparation = std::move(result);
  }
  const std::optional<usize>& failRead() const
  {
    return m_FailRead;
  }
  const std::optional<usize>& failWrite() const
  {
    return m_FailWrite;
  }
  const std::vector<RecordedTransfer>& reads() const
  {
    return m_Reads;
  }
  const std::vector<uint64>& reserved() const
  {
    return m_Reserved;
  }
  const std::optional<uint64>& beforePrepare() const
  {
    return m_BeforePrepare;
  }
  const Result<>& preparation() const
  {
    return m_Preparation;
  }

  Result<> prepareForWrite() override
  {
    m_BeforePrepare = CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes();
    return m_Preparation;
  }

  Result<> copyIntoBuffer(usize startIndex, nonstd::span<int32> buffer) const override
  {
    m_Reads.push_back({startIndex, buffer.size()});
    if(m_FailRead == m_Reads.size())
    {
      return MakeErrorResult(k_SourceReadFailure, "Injected aligned read failure.");
    }
    return DataStore<int32>::copyIntoBuffer(startIndex, buffer);
  }

  [[nodiscard]] Result<> copyFromBuffer(usize startIndex, nonstd::span<const int32> buffer) override
  {
    m_Writes.push_back({startIndex, buffer.size()});
    m_Reserved.push_back(CacheMemoryBudgetManager::Instance().reservedWorkingMemoryBytes());
    if(m_FailWrite == m_Writes.size())
    {
      return MakeErrorResult(k_DestinationWriteFailure, "Injected aligned write failure.");
    }
    if(m_ChunkShapeAfterFirstWrite.has_value())
    {
      m_ChunkShape = m_ChunkShapeAfterFirstWrite;
      m_ChunkShapeAfterFirstWrite.reset();
    }
    return DataStore<int32>::copyFromBuffer(startIndex, buffer);
  }

private:
  std::optional<usize> m_FailRead;
  std::optional<usize> m_FailWrite;
  mutable std::vector<RecordedTransfer> m_Reads;
  std::vector<uint64> m_Reserved;
  std::optional<uint64> m_BeforePrepare;
  Result<> m_Preparation;
  IDataStore::StoreType m_StoreType;
  std::optional<ShapeType> m_ChunkShape;
  std::vector<RecordedTransfer> m_Writes;
  mutable usize m_ChunkShapeQueries = 0;
  std::optional<ShapeType> m_ChunkShapeAfterFirstWrite;
};
} // namespace

namespace Catch
{
/**
 * @brief Prints a recorded write in assertion messages.
 */
template <>
struct StringMaker<RecordedTransfer>
{
  static std::string convert(const RecordedTransfer& write)
  {
    return "{" + std::to_string(write.start_index) + ", " + std::to_string(write.value_count) + "}";
  }
};
} // namespace Catch

TEST_CASE("DataStore copyFrom follows the destination chunk grid only for out-of-core destinations", "[simplnx][DataStore][DataStoreBulk][ChunkAlignedTransfer]")
{
  // Two int32 components per tuple: a slice of 64 x 256 tuples is 128 KiB, and 1 MiB is 131072 tuples.
  const ShapeType tupleShape{12, 64, 256};
  constexpr usize k_SliceTuples = usize{64} * 256;
  constexpr usize k_Tuples = 12 * k_SliceTuples;
  constexpr usize k_PageValues = usize{1024} * 1024 / sizeof(int32);
  DataStore<int32> source(tupleShape, ShapeType{2}, 0);
  for(usize index = 0; index < source.getSize(); ++index)
  {
    source.setValue(index, static_cast<int32>(index * 3 + 1));
  }
  const auto requireCopied = [&](const ChunkReportingDataStore& destination, usize destinationTuple, usize tupleCount) {
    REQUIRE(std::equal(source.data(), source.data() + tupleCount * 2, destination.data() + destinationTuple * 2));
  };

  SECTION("An in-memory destination with a chunk grid keeps 1 MiB pages and does not query the grid")
  {
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::InMemory, ShapeType{4, 64, 256});
    auto result = destination.copyFrom(0, source, 0, k_Tuples);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{0, k_PageValues}, {k_PageValues, k_PageValues / 2}});
    CHECK(destination.chunkShapeQueries() == 0);
    requireCopied(destination, 0, k_Tuples);
  }

  SECTION("An out-of-core destination without a chunk grid keeps 1 MiB pages")
  {
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, std::nullopt);
    auto result = destination.copyFrom(0, source, 0, k_Tuples);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{0, k_PageValues}, {k_PageValues, k_PageValues / 2}});
    requireCopied(destination, 0, k_Tuples);
  }

  SECTION("A copy of at most 1 MiB does not query the grid")
  {
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, ShapeType{4, 64, 256});
    auto result = destination.copyFrom(0, source, 0, 8 * k_SliceTuples);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{0, k_PageValues}});
    CHECK(destination.chunkShapeQueries() == 0);
    requireCopied(destination, 0, 8 * k_SliceTuples);
  }

  SECTION("A copy smaller than one aligned unit keeps 1 MiB pages")
  {
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, ShapeType{12, 64, 256});
    auto result = destination.copyFrom(0, source, 0, 10 * k_SliceTuples);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{0, k_PageValues}, {k_PageValues, k_PageValues / 4}});
    CHECK(destination.chunkShapeQueries() == 1);
    requireCopied(destination, 0, 10 * k_SliceTuples);
  }

  SECTION("An out-of-core destination gets an unaligned head and chunk-aligned pieces")
  {
    constexpr usize k_Offset = 100;
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, ShapeType{4, 64, 256});
    auto result = destination.copyFrom(k_Offset, source, 0, k_Tuples - k_Offset);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{2 * k_Offset, 2 * (4 * k_SliceTuples - k_Offset)}, {usize{2} * 4 * k_SliceTuples, usize{2} * 8 * k_SliceTuples}});
    // One query selects the path, then one query plans each piece.
    CHECK(destination.chunkShapeQueries() == 3);
    requireCopied(destination, k_Offset, k_Tuples - k_Offset);
  }

  SECTION("The grid is queried again before each piece")
  {
    constexpr usize k_Offset = 100;
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, ShapeType{4, 64, 256});
    destination.setChunkShapeAfterFirstWrite(ShapeType{3, 64, 256});
    auto result = destination.copyFrom(k_Offset, source, 0, k_Tuples - k_Offset);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    // Slice 4 is not on the three-slice grid, so an unaligned piece runs to slice 6 before the aligned tail.
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{2 * k_Offset, 2 * (4 * k_SliceTuples - k_Offset)},
                                                                {usize{2} * 4 * k_SliceTuples, usize{2} * 2 * k_SliceTuples},
                                                                {usize{2} * 6 * k_SliceTuples, usize{2} * 6 * k_SliceTuples}});
    requireCopied(destination, k_Offset, k_Tuples - k_Offset);
  }

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
  SECTION("The piece byte target caps each aligned piece")
  {
    // Three slices of 128 KiB. The copy of twelve slices then needs four aligned pieces.
    constexpr usize k_PieceBytes = 3 * k_SliceTuples * 2 * sizeof(int32);
    SetAlignedCopyTargetBytesForTesting(k_PieceBytes);
    const auto restoreTarget = MakeScopeGuard([]() noexcept { SetAlignedCopyTargetBytesForTesting(0); });
    REQUIRE(GetAlignedCopyTargetBytesForTesting() == k_PieceBytes);
    ChunkReportingDataStore destination(tupleShape, IDataStore::StoreType::OutOfCore, ShapeType{1, 64, 256});
    auto result = destination.copyFrom(0, source, 0, k_Tuples);
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    constexpr usize k_PieceValues = usize{2} * 3 * k_SliceTuples;
    CHECK(destination.writes() == std::vector<RecordedTransfer>{{0, k_PieceValues}, {k_PieceValues, k_PieceValues}, {2 * k_PieceValues, k_PieceValues}, {3 * k_PieceValues, k_PieceValues}});
    requireCopied(destination, 0, k_Tuples);
  }
#endif
}

#if defined(SIMPLNX_BUILD_TESTS) && SIMPLNX_BUILD_TESTS
TEST_CASE("The chunk-aligned copy piece target is 32 MiB unless a test overrides it", "[simplnx][DataStore][DataStoreBulk][ChunkAlignedTransfer]")
{
  STATIC_REQUIRE(k_AlignedCopyTargetBytes == usize{32} * 1024 * 1024);
  const auto restoreTarget = MakeScopeGuard([]() noexcept { SetAlignedCopyTargetBytesForTesting(0); });
  CHECK(GetAlignedCopyTargetBytesForTesting() == k_AlignedCopyTargetBytes);
  SetAlignedCopyTargetBytesForTesting(4096);
  CHECK(GetAlignedCopyTargetBytesForTesting() == 4096);
  SetAlignedCopyTargetBytesForTesting(0);
  CHECK(GetAlignedCopyTargetBytesForTesting() == k_AlignedCopyTargetBytes);
}
#endif

TEST_CASE("DataStoreBulk copyFrom rejects wrapped tuple ranges before transfer", "[simplnx][DataStoreBulk][ChunkAlignedTransfer]")
{
  constexpr usize k_Max = std::numeric_limits<usize>::max();
  const auto storage = GENERATE(IDataStore::StoreType::InMemory, IDataStore::StoreType::OutOfCore);
  TrackingDataStore source({8}, {2}, 3);
  ChunkReportingDataStore destination({8}, storage, ShapeType{2});
  RequireErrorCode(destination.copyFrom(1, source, 0, k_Max), -14602);
  RequireErrorCode(destination.copyFrom(0, source, 0, k_Max / 2 + 1), -14602);
  RequireErrorCode(destination.copyFrom(0, source, k_Max, 1), -14603);
  RequireErrorCode(destination.copyFrom(0, source, 9, 0), -14603);
  RequireErrorCode(destination.copyFrom(8, source, 0, 0), -14600);
  auto empty = destination.copyFrom(7, source, 8, 0);
  SIMPLNX_RESULT_REQUIRE_VALID(empty);
  CHECK(source.m_bulk_read_calls == 0);
  CHECK(destination.writes().empty());
  CHECK(destination.chunkShapeQueries() == 0);
  CHECK_FALSE(destination.beforePrepare().has_value());
  RequireAllValues(destination.data(), destination.getSize(), 0);
  auto exactEnd = destination.copyFrom(6, source, 6, 2);
  SIMPLNX_RESULT_REQUIRE_VALID(exactEnd);
  RequireAllValues(destination.data() + 12, 4, 3);
}

TEST_CASE("DataStoreBulk aligned copy preserves offsets and the first transfer error", "[simplnx][DataStoreBulk][ChunkAlignedTransfer]")
{
  constexpr usize k_Unit = 65536;
  constexpr usize k_Values = k_Unit * 2;
  constexpr usize k_Bytes = k_Values * sizeof(int32);
  constexpr usize k_Source = 7;
  constexpr usize k_Dest = k_Unit;
  const ShapeType shape{4 * k_Unit + 1};
  ChunkReportingDataStore source(shape, IDataStore::StoreType::InMemory, std::nullopt);
  ChunkReportingDataStore destination(shape, IDataStore::StoreType::OutOfCore, ShapeType{k_Unit});
  std::iota(source.data(), source.data() + source.getSize(), 1);
  destination.setPreparation(MakeWarningVoidResult(k_PreparationProbeWarning, "Prepared destination."));
  auto& manager = CacheMemoryBudgetManager::Instance();
  const auto previous = manager.budgetBytes();
  const auto restore = MakeScopeGuard([&]() noexcept {
    manager.setBudgetBytes(previous);
    SetAlignedCopyTargetBytesForTesting(0);
  });
  manager.setBudgetBytes(uint64{16} * 1024 * 1024);
  SetAlignedCopyTargetBytesForTesting(3 * k_Bytes);
  const auto pressure = manager.reserveWorkingMemory(manager.maximumWorkingMemoryBytes() - k_Bytes - 3);
  const auto initial = manager.reservedWorkingMemoryBytes();

  const auto failure = GENERATE(0, k_SourceReadFailure, k_DestinationWriteFailure, k_PreparationProbeError);
  CAPTURE(failure);
  if(failure == k_SourceReadFailure)
  {
    source.setFailRead(2);
  }
  else if(failure == k_DestinationWriteFailure)
  {
    destination.setFailWrite(2);
  }
  else if(failure == k_PreparationProbeError)
  {
    destination.setPreparation(MakeErrorResult(k_PreparationProbeError, "Cannot prepare destination."));
  }
  const auto result = destination.copyFrom(k_Dest, source, k_Source, 3 * k_Unit);
  CHECK(manager.reservedWorkingMemoryBytes() == initial);
  CHECK(destination.beforePrepare() == initial);
  if(destination.preparation().invalid())
  {
    RequireErrorCode(result, k_PreparationProbeError);
    CHECK(source.reads().empty());
    CHECK(destination.writes().empty());
    return;
  }
  const bool failed = source.failRead() || destination.failWrite();
  std::vector<RecordedTransfer> reads{
      {.start_index = 2 * k_Source, .value_count = k_Values}, {.start_index = 2 * k_Source + k_Values, .value_count = k_Values}, {.start_index = 2 * k_Source + 2 * k_Values, .value_count = k_Values}};
  std::vector<RecordedTransfer> writes{
      {.start_index = k_Values, .value_count = k_Values}, {.start_index = 2 * k_Values, .value_count = k_Values}, {.start_index = 3 * k_Values, .value_count = k_Values}};
  reads.resize(failed ? 2 : 3);
  writes.resize(source.failRead() ? 1 : reads.size());
  CHECK(source.reads() == reads);
  CHECK(destination.writes() == writes);
  CHECK(destination.reserved() == std::vector<uint64>(writes.size(), initial + k_Bytes));
  if(failed)
  {
    RequireErrorCode(result, source.failRead() ? k_SourceReadFailure : k_DestinationWriteFailure);
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }
  REQUIRE(result.warnings().size() == 1);
  CHECK(result.warnings().front().code == k_PreparationProbeWarning);
  const usize copied = failed ? k_Values : 3 * k_Values;
  RequireAllValues(destination.data(), k_Values, 0);
  CHECK(std::equal(source.data() + 2 * k_Source, source.data() + 2 * k_Source + copied, destination.data() + k_Values));
  RequireAllValues(destination.data() + k_Values + copied, destination.getSize() - k_Values - copied, 0);
}

TEST_CASE("DataStoreBulk aligned copy routing boundaries", "[simplnx][DataStoreBulk][ChunkAlignedTransfer]")
{
  constexpr usize k_Page = 131072;
  constexpr usize k_Count = k_Page + 1;
  DataStore<int32> source({k_Count}, {2}, 7);
  auto& manager = CacheMemoryBudgetManager::Instance();
  const auto previous = manager.budgetBytes();
  const auto restore = MakeScopeGuard([&]() noexcept {
    manager.setBudgetBytes(previous);
    SetAlignedCopyTargetBytesForTesting(0);
  });
  manager.setBudgetBytes(uint64{16} * 1024 * 1024);
  SetAlignedCopyTargetBytesForTesting(usize{2} * 1024 * 1024);
  usize unit = 98304;
  uint64 grant = uint64{2} * 1024 * 1024;
  std::vector<RecordedTransfer> expected;
  SECTION("One complete tuple above 1 MiB")
  {
    expected = {{.start_index = 0, .value_count = 2 * unit}, {.start_index = 2 * unit, .value_count = 2 * (k_Count - unit)}};
  }
  SECTION("Exactly one aligned unit larger than 1 MiB")
  {
    unit = k_Count;
    expected = {{.start_index = 0, .value_count = 2 * k_Count}};
  }
  SECTION("One tuple exceeds the target")
  {
    SetAlignedCopyTargetBytesForTesting(1);
    expected = {{.start_index = 0, .value_count = 2 * k_Page}, {.start_index = 2 * k_Page, .value_count = 2}};
  }
  SECTION("Less than one unit available")
  {
    grant = unit * 2 * sizeof(int32) - 1;
    expected = {{.start_index = 0, .value_count = 2 * k_Page}, {.start_index = 2 * k_Page, .value_count = 2}};
  }
  const auto pressure = manager.reserveWorkingMemory(manager.maximumWorkingMemoryBytes() - grant);
  const uint64 initial = manager.reservedWorkingMemoryBytes();
  ChunkReportingDataStore destination({k_Count + 1}, IDataStore::StoreType::OutOfCore, ShapeType{unit});
  const auto result = destination.copyFrom(0, source, 0, k_Count);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(destination.writes() == expected);
  CHECK(manager.reservedWorkingMemoryBytes() == initial);
  const uint64 scratch = expected.front().value_count == 2 * k_Page ? 0 : k_Count * 2 * sizeof(int32);
  CHECK(destination.reserved() == std::vector<uint64>(expected.size(), initial + scratch));
  RequireAllValues(destination.data(), k_Count * 2, 7);
  RequireAllValues(destination.data() + k_Count * 2, 2, 0);
}

TEST_CASE("DataStoreBulk aligned Boolean copy preserves values and offsets", "[simplnx][DataStoreBulk][ChunkAlignedTransfer]")
{
  constexpr usize k_Unit = usize{256} * 1024;
  constexpr usize k_SourceOffset = 7;
  struct BooleanDestination : DataStore<bool>
  {
    BooleanDestination()
    : DataStore<bool>({5 * k_Unit}, {2}, true)
    {
    }
    std::vector<RecordedTransfer> writes;

    StoreType getStoreType() const override
    {
      return StoreType::OutOfCore;
    }
    std::optional<ShapeType> getChunkShape() const override
    {
      return ShapeType{k_Unit};
    }
    Result<> copyFromBuffer(usize startIndex, nonstd::span<const bool> buffer) override
    {
      writes.push_back({.start_index = startIndex, .value_count = buffer.size()});
      return DataStore<bool>::copyFromBuffer(startIndex, buffer);
    }
  } destination;
  DataStore<bool> source({5 * k_Unit}, {2}, false);
  for(usize index = 0; index < source.getSize(); ++index)
  {
    source.setValue(index, index % 3 == 0);
  }
  auto& manager = CacheMemoryBudgetManager::Instance();
  const auto previous = manager.budgetBytes();
  const auto restore = MakeScopeGuard([&]() noexcept {
    manager.setBudgetBytes(previous);
    SetAlignedCopyTargetBytesForTesting(0);
  });
  manager.setBudgetBytes(uint64{16} * 1024 * 1024);
  SetAlignedCopyTargetBytesForTesting(2 * k_Unit * sizeof(bool));
  const auto result = destination.copyFrom(k_Unit, source, k_SourceOffset, 3 * k_Unit);
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  CHECK(destination.writes == std::vector<RecordedTransfer>{{.start_index = 2 * k_Unit, .value_count = 2 * k_Unit},
                                                            {.start_index = 4 * k_Unit, .value_count = 2 * k_Unit},
                                                            {.start_index = 6 * k_Unit, .value_count = 2 * k_Unit}});
  for(usize index = 0; index < destination.getSize(); ++index)
  {
    const bool expected = index < 2 * k_Unit || index >= 8 * k_Unit || (index - 2 * k_Unit + 2 * k_SourceOffset) % 3 == 0;
    REQUIRE(destination.getValue(index) == expected);
  }
}
