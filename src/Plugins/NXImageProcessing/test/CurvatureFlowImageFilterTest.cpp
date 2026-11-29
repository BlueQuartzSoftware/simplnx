#include "ImageFilterIntegrationTestUtils.hpp"
#include "ItkGoldenTestUtils.hpp"
#include "ReconstructionFilterTestUtils.hpp"

#include "NXImageProcessing/Filters/CurvatureFlowImageFilter.hpp"
#include "NXImageProcessing/Filters/GradientMagnitudeImageFilter.hpp"
#include "NXImageProcessing/Filters/MinMaxCurvatureFlowImageFilter.hpp"
#include "NXImageProcessing/utils/TerminalConversionDiagnostics.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Extent.hpp"
#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/Common/TypesUtility.hpp"
#include "simplnx/Core/Application.hpp"
#include "simplnx/Core/Preferences.hpp"
#include "simplnx/DataStructure/AbstractDataStore.hpp"
#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataPath.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/IDataArray.hpp"
#include "simplnx/DataStructure/IDataStore.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Filter/Arguments.hpp"
#include "simplnx/Filter/IFilter.hpp"
#include "simplnx/Filter/IParameter.hpp"
#include "simplnx/UnitTest/AlgorithmTestScope.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"
#include "simplnx/Utilities/ImageProcessing/FiniteDifferenceEngine.hpp"
#include "simplnx/Utilities/ImageProcessing/ImageProcessingConstants.hpp"
#include "simplnx/Utilities/ImageProcessing/WorkingMemory.hpp"
#include "simplnx/Utilities/Parsing/HDF5/IO/DatasetIO.hpp"

#include <catch2/catch.hpp>
#include <nonstd/span.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace nx::core;
namespace rt = recon_test;

namespace
{
using CurvFilterType = CurvatureFlowImageFilter;

// Sets the geometry, input, and output keys plus TimeStep and NumberOfIterations on the Arguments. The helper runs
// preflight and execute, and requires that both steps succeed.
void RunCurvatureFlow(IFilter& filter, DataStructure& dataStructure, const DataPath& inputPath, float64 timeStep, uint32 numberOfIterations, const std::string& outputName = "Output")
{
  const DataPath geomPath = inputPath.getParent().getParent();
  Arguments args;
  args.insertOrAssign(CurvFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
  args.insertOrAssign(CurvFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CurvFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>(outputName));
  args.insertOrAssign(CurvFilterType::k_TimeStep_Key, std::make_any<float64>(timeStep));
  args.insertOrAssign(CurvFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(numberOfIterations));
  auto preflightResult = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);
  auto executeResult = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
}

} // namespace

namespace
{
/**
 * @class CurvatureFlowForwardingStore
 * @brief Forwards transfers to a resident DataStore and can inject faults during a checked no-op copy.
 * @details The distinct endpoint type selects the streamed conversion fallback without a backing file.
 * @tparam T Pixel type of the resident store.
 */
template <class T>
class CurvatureFlowForwardingStore : public AbstractDataStore<T>
{
public:
  explicit CurvatureFlowForwardingStore(const ShapeType& shape, bool failRead = false, bool failWrite = false, bool reportOutOfCore = false, std::atomic_bool* cancelOnReadPtr = nullptr)
  : m_Store(shape, ShapeType{1}, T{})
  , m_FailRead(failRead)
  , m_FailWrite(failWrite)
  , m_ReportOutOfCore(reportOutOfCore)
  , m_CancelOnReadPtr(cancelOnReadPtr)
  {
  }
  ~CurvatureFlowForwardingStore() override = default;
  CurvatureFlowForwardingStore(const CurvatureFlowForwardingStore&) = delete;
  CurvatureFlowForwardingStore(CurvatureFlowForwardingStore&&) = delete;
  CurvatureFlowForwardingStore& operator=(const CurvatureFlowForwardingStore&) = delete;
  CurvatureFlowForwardingStore& operator=(CurvatureFlowForwardingStore&&) = delete;

  usize getNumberOfTuples() const override
  {
    return m_Store.getNumberOfTuples();
  }
  const ShapeType& getTupleShape() const override
  {
    return m_Store.getTupleShape();
  }
  usize getNumberOfComponents() const override
  {
    return 1;
  }
  const ShapeType& getComponentShape() const override
  {
    return m_Store.getComponentShape();
  }
  Result<> resizeTuples(const ShapeType& shape) override
  {
    return m_Store.resizeTuples(shape);
  }
  DataType getDataType() const override
  {
    return m_Store.getDataType();
  }
  IDataStore::StoreType getStoreType() const override
  {
    return m_ReportOutOfCore ? IDataStore::StoreType::OutOfCore : IDataStore::StoreType::InMemory;
  }
  std::map<std::string, std::string> getRecoveryMetadata() const override
  {
    return {};
  }
  usize getTypeSize() const override
  {
    return sizeof(T);
  }
  std::unique_ptr<IDataStore> deepCopy(const std::string& format) const override
  {
    return m_Store.deepCopy(format);
  }
  std::unique_ptr<IDataStore> createNewInstance() const override
  {
    return m_Store.createNewInstance();
  }
  std::pair<int32, std::string> writeBinaryFile(const std::string& path) const override
  {
    return m_Store.writeBinaryFile(path);
  }
  std::pair<int32, std::string> writeBinaryFile(std::ostream& stream) const override
  {
    return m_Store.writeBinaryFile(stream);
  }
  T getValue(usize index) const override
  {
    return m_Store.getValue(index);
  }
  void setValue(usize index, T value) override
  {
    m_Store.setValue(index, value);
  }
  Result<> copyIntoBuffer(usize offset, nonstd::span<T> values) const override
  {
    m_ReadRanges.emplace_back(offset, values.size());
    const usize read = m_ReadRanges.size();
    if(m_CancelOnReadPtr != nullptr && read == m_CancelReadAt)
    {
      m_CancelOnReadPtr->store(true);
    }
    Result<> result;
    if(m_FailRead)
    {
      result = MakeErrorResult(k_ReadFailure, "Injected Curvature Flow input transfer failure.");
    }
    else if(read == m_FailReadAt)
    {
      result = MakeErrorResult(k_DelayedReadFailure, "Injected delayed Curvature Flow input transfer failure.");
    }
    else
    {
      result = m_Store.copyIntoBuffer(offset, values);
    }
    if(m_WarnOnRead || read == m_WarnReadAt)
    {
      result.warnings().push_back({.code = k_ReadWarning, .message = "Injected Curvature Flow read warning."});
    }
    return result;
  }
  Result<> copyFromBuffer(usize offset, nonstd::span<const T> values) override
  {
    m_WriteRanges.emplace_back(offset, values.size());
    const usize write = m_WriteRanges.size();
    Result<> result = (m_FailWrite || write == m_FailWriteAt) ? MakeErrorResult(k_WriteFailure, "Injected Curvature Flow output transfer failure.") : m_Store.copyFromBuffer(offset, values);
    if(m_WarnOnWrite)
    {
      result.warnings().push_back({.code = k_WriteWarning, .message = "Injected Curvature Flow write warning."});
    }
    if(m_CancelOnWritePtr != nullptr && write == m_CancelWriteAt)
    {
      m_CancelOnWritePtr->store(true);
    }
    return result;
  }
  Result<std::vector<T>> readExtent(const Extent& extent) const override
  {
    return m_Store.readExtent(extent);
  }
  Result<> readExtentIntoBuffer(const Extent& extent, nonstd::span<T> destination) const override
  {
    return m_Store.readExtentIntoBuffer(extent, destination);
  }
  Result<> writeExtent(const Extent& extent, nonstd::span<const T> values) override
  {
    return m_Store.writeExtent(extent, values);
  }
  T at(usize index) const override
  {
    return m_Store.at(index);
  }
  void add(usize index, T value) override
  {
    m_Store.add(index, value);
  }
  void sub(usize index, T value) override
  {
    m_Store.sub(index, value);
  }
  void mul(usize index, T value) override
  {
    m_Store.mul(index, value);
  }
  void div(usize index, T value) override
  {
    m_Store.div(index, value);
  }
  void rem(usize index, T value) override
  {
    m_Store.rem(index, value);
  }
  void bitwiseAND(usize index, T value) override
  {
    m_Store.bitwiseAND(index, value);
  }
  void bitwiseOR(usize index, T value) override
  {
    m_Store.bitwiseOR(index, value);
  }
  void bitwiseXOR(usize index, T value) override
  {
    m_Store.bitwiseXOR(index, value);
  }
  void bitwiseLShift(usize index, T value) override
  {
    m_Store.bitwiseLShift(index, value);
  }
  void bitwiseRShift(usize index, T value) override
  {
    m_Store.bitwiseRShift(index, value);
  }
  void byteSwap(usize index) override
  {
    m_Store.byteSwap(index);
  }
  void swap(usize left, usize right) override
  {
    m_Store.swap(left, right);
  }
  Result<> readHdf5(const hdf5::DatasetIO& dataset) override
  {
    return m_Store.readHdf5(dataset);
  }
  Result<> writeHdf5(hdf5::DatasetIO& dataset) const override
  {
    return m_Store.writeHdf5(dataset);
  }
  usize readCount() const
  {
    return m_ReadRanges.size();
  }
  usize writeCount() const
  {
    return m_WriteRanges.size();
  }
  const auto& readRanges() const
  {
    return m_ReadRanges;
  }
  const auto& writeRanges() const
  {
    return m_WriteRanges;
  }
  void cancelOnRead(usize call, std::atomic_bool& shouldCancel)
  {
    m_CancelReadAt = call;
    m_CancelOnReadPtr = &shouldCancel;
  }
  void warnOnRead(usize call)
  {
    m_WarnReadAt = call;
  }
  void failReadAt(usize call)
  {
    m_FailReadAt = call;
  }
  void failWriteAt(usize call)
  {
    m_FailWriteAt = call;
  }
  void warnOnReads()
  {
    m_WarnOnRead = true;
  }
  void warnOnWrites()
  {
    m_WarnOnWrite = true;
  }
  void cancelOnWrite(usize call, std::atomic_bool& shouldCancel)
  {
    m_CancelWriteAt = call;
    m_CancelOnWritePtr = &shouldCancel;
  }

private:
  static constexpr int32 k_ReadFailure = -28890;
  static constexpr int32 k_WriteFailure = -28891;
  static constexpr int32 k_DelayedReadFailure = -28892;
  static constexpr int32 k_ReadWarning = -28893;
  static constexpr int32 k_WriteWarning = -28894;

  DataStore<T> m_Store;
  bool m_FailRead = false;
  bool m_FailWrite = false;
  bool m_ReportOutOfCore = false;
  std::atomic_bool* m_CancelOnReadPtr = nullptr;
  mutable std::vector<std::pair<usize, usize>> m_ReadRanges;
  std::vector<std::pair<usize, usize>> m_WriteRanges;
  usize m_CancelReadAt = 1;
  usize m_WarnReadAt = 0;
  usize m_FailReadAt = std::numeric_limits<usize>::max();
  usize m_FailWriteAt = std::numeric_limits<usize>::max();
  bool m_WarnOnRead = false;
  bool m_WarnOnWrite = false;
  usize m_CancelWriteAt = std::numeric_limits<usize>::max();
  std::atomic_bool* m_CancelOnWritePtr = nullptr;
};

struct CurvatureFlowTestOptions
{
  float64 time_step;
  uint32 iterations;
};

Arguments MakeCurvatureFlowArgs(const DataPath& inputPath, const CurvatureFlowTestOptions& options)
{
  Arguments args;
  args.insertOrAssign(CurvatureFlowImageFilter::k_InputImageGeomPath_Key, std::make_any<DataPath>(inputPath.getParent().getParent()));
  args.insertOrAssign(CurvatureFlowImageFilter::k_InputImageDataPath_Key, std::make_any<DataPath>(inputPath));
  args.insertOrAssign(CurvatureFlowImageFilter::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
  args.insertOrAssign(CurvatureFlowImageFilter::k_TimeStep_Key, std::make_any<float64>(options.time_step));
  args.insertOrAssign(CurvatureFlowImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(options.iterations));
  return args;
}

template <class T>
void RequireCurvatureFlowConstant(DataStructure& dataStructure, const DataPath& inputPath, T expected, const CurvatureFlowTestOptions& options)
{
  const CurvatureFlowImageFilter filter;
  const Arguments args = MakeCurvatureFlowArgs(inputPath, options);
  const auto preflightResult = filter.preflight(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_VALID(preflightResult.output_actions);

  REQUIRE((preflightResult.output_actions.value().actions.size() == 1));
  const auto* actionPtr = dynamic_cast<const CreateArrayAction*>(preflightResult.output_actions.value().actions.front().get());

  REQUIRE((actionPtr != nullptr));

  REQUIRE((actionPtr->type() == GetDataType<T>()));

  REQUIRE((actionPtr->dims() == ShapeType{1, 1, 1}));

  REQUIRE((actionPtr->componentDims() == ShapeType{1}));

  const auto executeResult = filter.execute(dataStructure, args);

  SIMPLNX_RESULT_REQUIRE_VALID(executeResult.result);
  REQUIRE(executeResult.result.warnings().empty());
  const DataPath outputPath = inputPath.replaceName("Output");
  const IDataArray* outputArrayPtr = nullptr;
  REQUIRE_NOTHROW(outputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));

  REQUIRE((outputArrayPtr->getDataType() == GetDataType<T>()));

  REQUIRE((outputArrayPtr->getTupleShape() == ShapeType{1, 1, 1}));

  REQUIRE((outputArrayPtr->getComponentShape() == ShapeType{1}));
  const DataArray<T>* valuesPtr = nullptr;
  REQUIRE_NOTHROW(valuesPtr = &dataStructure.getDataRefAs<DataArray<T>>(outputPath));

  REQUIRE((valuesPtr->getDataStoreRef().getValue(0) == expected));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
} // namespace

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: invalid time step is rejected before execution", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const float64 timeStep = GENERATE(-0.05, std::numeric_limits<float64>::quiet_NaN(), std::numeric_limits<float64>::infinity(), -std::numeric_limits<float64>::infinity());
  const uint32 iterations = GENERATE(0u, 1u);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 1, 1, 1, {7});
  const CurvatureFlowImageFilter filter;
  const auto result = filter.preflight(dataStructure, MakeCurvatureFlowArgs(inputPath, {.time_step = timeStep, .iterations = iterations}));
  // Preflight must reject an invalid time step even when the requested iteration count is zero.

  SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);

  REQUIRE((result.output_actions.errors().front().code == -28800));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: constant finite input preserves type and value", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]", int8, uint8, int16,
                   uint16, int32, uint32, int64, uint64, float32, float64)
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 1, 1, 1, {TestType{7}});
  // A constant has zero first derivatives, so the independent expected update is exactly zero.
  RequireCurvatureFlowConstant(dataStructure, inputPath, TestType{7}, {.time_step = 0.05, .iterations = 2});
}

TEMPLATE_TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: zero operation copies int64 values exactly", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]", int64, uint64)
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool zeroIterations = GENERATE(false, true);
  constexpr TestType k_InputValue = (TestType{1} << 53) + TestType{1};
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 1, 1, 1, {k_InputValue});
  // This integer and its nearest Float64 value differ by one.
  RequireCurvatureFlowConstant(dataStructure, inputPath, k_InputValue, {.time_step = zeroIterations ? 0.05 : 0.0, .iterations = zeroIterations ? 0u : 1u});
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: independent one-step stencil truncates then clips once", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool clip = GENERATE(false, true);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 3, 3, 1, {0, 0, 0, 0, 100, 100, 0, 100, 100});
  const CurvatureFlowImageFilter filter;
  const auto result = filter.execute(dataStructure, MakeCurvatureFlowArgs(inputPath, {.time_step = clip ? 10.0 : 0.05, .iterations = 1}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE((result.result.warnings().size() == (clip ? 1 : 0)));
  if(clip)
  {
    REQUIRE((result.result.warnings().front().code == -28803));
    REQUIRE((result.result.warnings().front().message.find(inputPath.replaceName("Output").toString()) != std::string::npos));
    REQUIRE((result.result.warnings().front().message.find("uint8") != std::string::npos));
  }
  const IDataArray* outputArrayPtr = nullptr;
  const DataPath outputPath = inputPath.replaceName("Output");
  REQUIRE_NOTHROW(outputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE((outputArrayPtr->getDataType() == DataType::uint8));
  REQUIRE((outputArrayPtr->getTupleShape() == ShapeType{1, 3, 3}));
  REQUIRE((outputArrayPtr->getComponentShape() == ShapeType{1}));
  const UInt8ArrayType* outputPtr = nullptr;
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(outputPath));
  // At the center: gradient=(50,50), second derivatives=(-100,-100), mixed derivative=25.
  // The level-set curvature update is -125: 100 + 0.05*(-125) = 93.75; dt=10 yields -1150.
  REQUIRE((outputPtr->getDataStoreRef().getValue(4) == (clip ? uint8{0} : uint8{93})));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEMPLATE_TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: native no-op preserves integer endpoints", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]", int64, uint64)
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const TestType value = GENERATE(std::numeric_limits<TestType>::lowest(), std::numeric_limits<TestType>::max());
  const bool zeroIterations = GENERATE(false, true);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 1, 1, 1, {value});
  RequireCurvatureFlowConstant(dataStructure, inputPath, value, {.time_step = zeroIterations ? 0.05 : 0.0, .iterations = zeroIterations ? 0u : 1u});
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: nonfinite terminal integer result errors", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 3, 3, 1, {0, 0, 0, 0, 100, 100, 0, 100, 100});
  const CurvatureFlowImageFilter filter;
  const auto result = filter.execute(dataStructure, MakeCurvatureFlowArgs(inputPath, {.time_step = std::numeric_limits<float64>::max(), .iterations = 1}));
  SIMPLNX_RESULT_REQUIRE_INVALID(result.result);
  REQUIRE((result.result.errors().front().code == -28802));
  REQUIRE((result.result.errors().size() == 1));
  const auto& message = result.result.errors().front().message;
  REQUIRE((message.find("1 nonfinite value at flat value index 4") != std::string::npos));
  REQUIRE((message.find(inputPath.replaceName("Output").toString()) != std::string::npos));
  REQUIRE((message.find("uint8") != std::string::npos));
  REQUIRE((message.find("Partial") == std::string::npos));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: streamed and ping-pong terminal routes honor the stencil", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool pingPong = GENERATE(false, true);
  const bool nonFinite = GENERATE(false, true);
  const ShapeType shape{2, 3, 3};
  const SizeVec3Type dims{3, 3, 2};
  const std::vector<uint8> field{0, 0, 0, 0, 100, 100, 0, 100, 100, 0, 0, 0, 0, 100, 100, 0, 100, 100};
  DataStore<uint8> input(shape, ShapeType{1}, uint8{0});
  const auto copyResult = input.copyFromBuffer(0, field);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
  CurvatureFlowForwardingStore<uint8> output(shape);
  for(usize index = 0; index < output.getSize(); ++index)
  {
    output.setValue(index, 73);
  }
  DataStore<float64> first(shape, ShapeType{1}, 0.0);
  DataStore<float64> second(shape, ShapeType{1}, 0.0);
  const std::atomic_bool shouldCancel{false};
  const float64 step = nonFinite ? std::numeric_limits<float64>::max() : 10.0;
  Result<> result;
  if(pingPong)
  {
    bool reportedCompletion = false;
    const IFilter::MessageHandler messageHandler{[&reportedCompletion](const IFilter::Message& message) {
      if(message.type == IFilter::Message::Type::Progress && message.progress == 100 && message.message.starts_with("Finite Difference: Completed Iterations"))
      {
        reportedCompletion = true;
      }
    }};
    result = image_processing::ApplyFiniteDifference3DPingPong<uint8, image_processing::detail::CurvatureFlowFn, float64, true, image_processing::detail::ReportCurvatureFlowConversion>(
        input, output, first, second, dims, {1.0, 1.0, 1.0}, image_processing::detail::CurvatureFlowFn{}, step, 1, shouldCancel, messageHandler);
    REQUIRE((reportedCompletion == !nonFinite));
  }
  else
  {
    result = image_processing::ApplyFiniteDifference<uint8, image_processing::detail::CurvatureFlowFn, true, image_processing::detail::ReportCurvatureFlowConversion>(
        input, output, dims, {1.0F, 1.0F, 1.0F}, image_processing::detail::CurvatureFlowFn{}, step, 1, shouldCancel, {});
  }
  if(nonFinite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().front().code == -28802));
    REQUIRE((result.errors().size() == 1));
    REQUIRE((result.errors().front().message.find("2 nonfinite values") != std::string::npos));
    REQUIRE((result.errors().front().message.find("index") == std::string::npos));
    REQUIRE((result.errors().front().message.find("Partial") == std::string::npos));
    REQUIRE((output.writeCount() == 0));
    for(usize index = 0; index < output.getSize(); ++index)
    {
      REQUIRE((output.getValue(index) == 73));
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE((result.warnings().size() == 1));
    REQUIRE((result.warnings().front().code == -28803));
    REQUIRE((result.warnings().front().message.find("clipped 2 finite values") != std::string::npos));
    REQUIRE((output.getValue(4) == 0));
    REQUIRE((output.getValue(13) == 0));
    REQUIRE((output.writeCount() == 2));
  }
  REQUIRE((output.getTupleShape() == shape));
  REQUIRE((output.getComponentShape() == ShapeType{1}));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: native no-op propagates transfer failures and cancellation", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const int scenario = GENERATE(0, 1, 2, 3);
  const ShapeType shape{1, 1, 1};
  std::atomic_bool shouldCancel{scenario == 2};
  CurvatureFlowForwardingStore<uint64> input(shape, scenario == 0, false, false, scenario == 3 ? &shouldCancel : nullptr);
  CurvatureFlowForwardingStore<uint64> output(shape, false, scenario == 1);
  input.setValue(0, std::numeric_limits<uint64>::max());
  output.setValue(0, 7);
  const auto result = image_processing::ApplyFiniteDifference<uint64, image_processing::detail::CurvatureFlowFn, true, image_processing::detail::ReportCurvatureFlowConversion>(
      input, output, {1, 1, 1}, {1.0F, 1.0F, 1.0F}, image_processing::detail::CurvatureFlowFn{}, 0.0, 1, shouldCancel, {});
  if(scenario >= 2)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE((input.readCount() == (scenario == 2 ? 0 : 1)));
    REQUIRE((output.writeCount() == 0));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().front().code == (scenario == 0 ? -28890 : -28891)));
  }
  REQUIRE((output.getValue(0) == 7));
  REQUIRE((output.getTupleShape() == shape));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: public cancellation preserves a completed read warning and the first failure", "[NXImageProcessing][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool failDuringCancel = GENERATE(false, true);
  DataStructure dataStructure;
  const auto input = rt::BuildImageFromPattern<uint8>(dataStructure, 1, 1, 2, {7, 9});
  std::atomic_bool cancel{false};
  auto readerPtr = std::make_shared<CurvatureFlowForwardingStore<uint8>>(ShapeType{2, 1, 1});
  readerPtr->setValue(0, 7);
  readerPtr->setValue(1, 9);
  readerPtr->warnOnRead(1);
  readerPtr->cancelOnRead(failDuringCancel ? 2 : 1, cancel);
  if(failDuringCancel)
  {
    readerPtr->failReadAt(2);
  }
  UInt8ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<UInt8ArrayType>(input));
  const auto replacement = inputPtr->setDataStore(readerPtr);
  SIMPLNX_RESULT_REQUIRE_VALID(replacement);
  const CurvatureFlowImageFilter filter;
  // Active iteration stages one Z plane per read. Zero step performs one bounded native read.
  const auto args = MakeCurvatureFlowArgs(input, {.time_step = failDuringCancel ? 0.05 : 0.0, .iterations = 1});
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE((readerPtr->readCount() == 0));
  const auto execution = filter.execute(dataStructure, args, nullptr, {}, cancel);
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE(cancel.load());
  REQUIRE((execution.result.errors().size() == 1));
  REQUIRE((execution.result.warnings().size() == 1));
  REQUIRE((execution.result.warnings().front().code == -28893));
  REQUIRE((execution.result.warnings().front().message == "Injected Curvature Flow read warning."));
  const auto& error = execution.result.errors().front();
  if(failDuringCancel)
  {
    REQUIRE((readerPtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 1}, {1, 1}}));
    REQUIRE((error.code == -28892));
    REQUIRE((error.message.find("Injected delayed Curvature Flow input transfer failure.") != std::string::npos));
    REQUIRE((error.message.find(input.toString()) != std::string::npos));
  }
  else
  {
    REQUIRE((readerPtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 2}}));
    REQUIRE((error.code == -1));
    REQUIRE((error.message == "Filter cancelled"));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::MinMaxCurvatureFlowImageFilter: input warning survives a later finite-difference read failure",
          "[NXImageProcessing][MinMaxCurvatureFlowImageFilter][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  DataStructure dataStructure;
  const auto input = rt::BuildImageFromPattern<float32>(dataStructure, 1, 1, 2, {4, 5});
  auto readerPtr = std::make_shared<CurvatureFlowForwardingStore<float32>>(ShapeType{2, 1, 1});
  readerPtr->setValue(0, 4);
  readerPtr->setValue(1, 5);
  readerPtr->warnOnRead(1);
  readerPtr->failReadAt(2);
  Float32ArrayType* inputPtr = nullptr;
  REQUIRE_NOTHROW(inputPtr = &dataStructure.getDataRefAs<Float32ArrayType>(input));
  const auto replacement = inputPtr->setDataStore(readerPtr);
  SIMPLNX_RESULT_REQUIRE_VALID(replacement);
  const MinMaxCurvatureFlowImageFilter filter;
  const auto args = image_integration::ImageArguments(filter, input, "Smoothed");
  const auto preflight = filter.preflight(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_VALID(preflight.output_actions);
  REQUIRE((readerPtr->readCount() == 0));
  const auto execution = filter.execute(dataStructure, args);
  SIMPLNX_RESULT_REQUIRE_INVALID(execution.result);
  REQUIRE((readerPtr->readRanges() == std::vector<std::pair<usize, usize>>{{0, 1}, {1, 1}}));
  REQUIRE((execution.result.errors().size() == 1));
  REQUIRE((execution.result.errors().front().code == -28892));
  REQUIRE((execution.result.errors().front().message.find("Injected delayed Curvature Flow input transfer failure.") != std::string::npos));
  REQUIRE((execution.result.warnings().size() == 1));
  REQUIRE((execution.result.warnings().front().code == -28893));
  REQUIRE((execution.result.warnings().front().message == "Injected Curvature Flow read warning."));
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: resident wrapper merges clipping warning with copy failure", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const image_processing::ScopedWorkingMemoryTuningOverride tuning(uint64{1024} * 1024);
  const ShapeType shape{2, 3, 3};
  CurvatureFlowForwardingStore<uint8> input(shape);
  const std::vector<uint8> field{0, 0, 0, 0, 100, 100, 0, 100, 100, 0, 0, 0, 0, 100, 100, 0, 100, 100};
  const auto copyResult = input.copyFromBuffer(0, field);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
  input.warnOnRead(1);
  // This endpoint selects the wrapper and injects its final-copy fault. Real backing is checked in the paired tests.
  CurvatureFlowForwardingStore<uint8> output(shape, false, true, true);
  output.warnOnWrites();
  const std::atomic_bool shouldCancel{false};
  const DataPath inputPath({"Fixture", "Input"});
  const DataPath outputPath({"Fixture", "Output"});
  const auto result = image_processing::ApplyFiniteDifference<uint8, image_processing::detail::CurvatureFlowFn, true, image_processing::detail::ReportCurvatureFlowConversion>(
      input, output, {3, 3, 2}, {1.0F, 1.0F, 1.0F}, image_processing::detail::CurvatureFlowFn{}, 10.0, 1, shouldCancel, {}, image_processing::detail::k_FiniteDifference2DResidentLimit,
      {&inputPath, &outputPath});
  SIMPLNX_RESULT_REQUIRE_INVALID(result);
  REQUIRE((result.errors().front().code == -28891));
  REQUIRE((result.errors().front().message.find(outputPath.toString()) != std::string::npos));
  REQUIRE((result.errors().front().message.find("Injected Curvature Flow output transfer failure.") != std::string::npos));
  REQUIRE((result.warnings().size() == 3));
  REQUIRE((result.warnings()[0].code == -28893));
  REQUIRE((result.warnings()[1].code == -28803));
  REQUIRE((result.warnings()[2].code == -28894));
  REQUIRE((input.readRanges() == std::vector<std::pair<usize, usize>>{{0, 18}}));
  REQUIRE((output.writeRanges() == std::vector<std::pair<usize, usize>>{{0, 18}}));
}

TEMPLATE_TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: floating output retains nonfinite and overflow behavior", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]", float32, float64)
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool nanInput = GENERATE(false, true);
  const TestType sign = GENERATE(TestType{-1}, TestType{1});
  DataStructure dataStructure;
  std::vector<TestType> field = nanInput ? std::vector<TestType>(9, std::numeric_limits<TestType>::quiet_NaN()) : std::vector<TestType>{0, 0, 0, 0, 100, 100, 0, 100, 100};
  for(auto& value : field)
  {
    value *= sign;
  }
  const DataPath inputPath = rt::BuildImageFromPattern<TestType>(dataStructure, 3, 3, 1, field);
  const CurvatureFlowImageFilter filter;
  const auto result = filter.execute(dataStructure, MakeCurvatureFlowArgs(inputPath, {.time_step = nanInput ? 0.05 : 1.0e40, .iterations = 1}));
  SIMPLNX_RESULT_REQUIRE_VALID(result.result);
  REQUIRE(result.result.warnings().empty());
  const DataPath outputPath = inputPath.replaceName("Output");
  const IDataArray* outputArrayPtr = nullptr;
  REQUIRE_NOTHROW(outputArrayPtr = &dataStructure.getDataRefAs<IDataArray>(outputPath));
  REQUIRE((outputArrayPtr->getDataType() == GetDataType<TestType>()));
  REQUIRE((outputArrayPtr->getTupleShape() == ShapeType{1, 3, 3}));
  REQUIRE((outputArrayPtr->getComponentShape() == ShapeType{1}));
  const DataArray<TestType>* outputPtr = nullptr;
  REQUIRE_NOTHROW(outputPtr = &dataStructure.getDataRefAs<DataArray<TestType>>(outputPath));
  const TestType center = outputPtr->getDataStoreRef().getValue(4);
  if(nanInput)
  {
    REQUIRE(std::isnan(center));
  }
  else if constexpr(std::is_same_v<TestType, float32>)
  {
    REQUIRE(std::isinf(center));
    REQUIRE((std::signbit(center) == (sign > 0)));
  }
  else
  {
    REQUIRE((center == Approx(sign * -1.25e42)));
  }
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: exact no-op uses bounded native transfers", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  constexpr usize k_ValuesPerMiB = (usize{1024} * 1024) / sizeof(uint64);
  constexpr usize k_Count = (2 * k_ValuesPerMiB) + 1;
  const ShapeType shape{1, 1, k_Count};
  CurvatureFlowForwardingStore<uint64> input(shape);
  CurvatureFlowForwardingStore<uint64> output(shape);
  input.setValue(0, std::numeric_limits<uint64>::max());
  input.setValue(k_ValuesPerMiB - 1, 17);
  input.setValue(k_ValuesPerMiB, 31);
  input.setValue(k_Count - 1, (uint64{1} << 53) + 1);
  const std::atomic_bool shouldCancel{false};
  const auto result = image_processing::ApplyFiniteDifference<uint64, image_processing::detail::CurvatureFlowFn, true, image_processing::detail::ReportCurvatureFlowConversion>(
      input, output, {k_Count, 1, 1}, {1.0F, 1.0F, 1.0F}, image_processing::detail::CurvatureFlowFn{}, 0.0, 1, shouldCancel, {});
  SIMPLNX_RESULT_REQUIRE_VALID(result);
  REQUIRE(result.warnings().empty());
  const std::vector<std::pair<usize, usize>> expectedRanges{{0, k_ValuesPerMiB}, {k_ValuesPerMiB, k_ValuesPerMiB}, {2 * k_ValuesPerMiB, 1}};
  REQUIRE((input.readRanges() == expectedRanges));
  REQUIRE((output.writeRanges() == expectedRanges));
  REQUIRE((output.getValue(k_ValuesPerMiB - 1) == 17));
  REQUIRE((output.getValue(k_ValuesPerMiB) == 31));
  REQUIRE((output.getValue(0) == std::numeric_limits<uint64>::max()));
  REQUIRE((output.getValue(k_Count - 1) == (uint64{1} << 53) + 1));
  REQUIRE((output.getTupleShape() == shape));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: synthetic delayed 3D exits retain clipping and transfer warnings", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const int route = GENERATE(0, 1, 2); // ping-pong delayed read, ping-pong cancellation, resident fallback cancellation
  const ShapeType shape{3, 3, 3};
  CurvatureFlowForwardingStore<uint8> input(shape);
  CurvatureFlowForwardingStore<uint8> output(shape);
  for(usize index = 0; index < output.getSize(); ++index)
  {
    output.setValue(index, 71);
  }
  const std::array<uint8, 9> plane{0, 0, 0, 0, 100, 100, 0, 100, 100};
  for(usize index = 0; index < 27; ++index)
  {
    input.setValue(index, plane.at(index % plane.size()));
  }
  input.warnOnReads();
  output.warnOnWrites();
  std::atomic_bool shouldCancel{false};
  if(route == 0)
  {
    input.failReadAt(3); // planes 0 and 1 are loaded before the first clipped output; loading plane 2 then fails
  }
  else
  {
    output.cancelOnWrite(1, shouldCancel);
  }
  Result<> result;
  if(route == 2)
  {
    result = image_processing::ApplyFiniteDifference<uint8, image_processing::detail::CurvatureFlowFn, true, image_processing::detail::ReportCurvatureFlowConversion>(
        input, output, {3, 3, 3}, {1.0F, 1.0F, 1.0F}, image_processing::detail::CurvatureFlowFn{}, 10.0, 1, shouldCancel, {});
  }
  else
  {
    DataStore<float64> first(shape, ShapeType{1}, 0.0);
    DataStore<float64> second(shape, ShapeType{1}, 0.0);
    result = image_processing::ApplyFiniteDifference3DPingPong<uint8, image_processing::detail::CurvatureFlowFn, float64, true, image_processing::detail::ReportCurvatureFlowConversion>(
        input, output, first, second, {3, 3, 3}, {1.0, 1.0, 1.0}, image_processing::detail::CurvatureFlowFn{}, 10.0, 1, shouldCancel, {});
  }
  if(route == 0)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().front().code == -28892));
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(shouldCancel.load());
  }
  REQUIRE((output.writeCount() == 1));
  REQUIRE((output.getValue(4) == 0));
  REQUIRE((output.getValue(13) == 71));
  const auto countWarnings = [&](int32 code) {
    return static_cast<usize>(std::count_if(result.warnings().begin(), result.warnings().end(), [code](const Warning& warning) { return warning.code == code; }));
  };
  REQUIRE((countWarnings(-28803) == 1));
  const auto clipped = std::ranges::find(result.warnings(), -28803, &Warning::code);
  REQUIRE((clipped->message.find("clipped 1 finite value") != std::string::npos));
  REQUIRE((clipped->message.find("Partial") != std::string::npos));
  REQUIRE((countWarnings(-28893) == input.readCount()));
  REQUIRE((countWarnings(-28894) == output.writeCount()));
  REQUIRE((result.warnings().size() == input.readCount() + output.writeCount() + 1));
  REQUIRE((output.getTupleShape() == shape));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: synthetic delayed 2D terminal exits retain warnings", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  Application::GetOrCreateInstance();
  const unit_test::PreferencesSentinel preferences(DataStorageMode::ForceInCore, 0);
  const bool cancel = GENERATE(false, true);
  const ShapeType shape{1, 3, 3};
  DataStore<uint8> input(shape, ShapeType{1}, uint8{0});
  const std::vector<uint8> field{0, 0, 0, 0, 100, 100, 0, 100, 100};
  const auto copyResult = input.copyFromBuffer(0, field);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
  CurvatureFlowForwardingStore<uint8> output(shape);
  for(usize index = 0; index < output.getSize(); ++index)
  {
    output.setValue(index, 71);
  }
  CurvatureFlowForwardingStore<float64> first(shape);
  CurvatureFlowForwardingStore<float64> second(shape);
  second.warnOnReads();
  output.warnOnWrites();
  std::atomic_bool shouldCancel{false};
  if(cancel)
  {
    output.cancelOnWrite(2, shouldCancel); // row 1 clips; cancellation follows its output write
  }
  else
  {
    second.failReadAt(3); // final row read follows the clipped center row
  }
  constexpr usize k_Limit = image_processing::detail::k_FiniteDifference2DFixedStateBytes + (12 * sizeof(float64));
  const auto plan = image_processing::detail::BuildFiniteDifference2DBufferPlan(3, 3, 1, sizeof(float64), k_Limit);
  REQUIRE((plan.core_cols == 3));
  REQUIRE((plan.core_rows == 1));
  const auto result = image_processing::ApplyFiniteDifference2DBounded<uint8, image_processing::detail::CurvatureFlowFn, float64, true, image_processing::detail::ReportCurvatureFlowConversion>(
      input, output, first, second, 3, 3, {1.0, 1.0, 1.0}, image_processing::detail::CurvatureFlowFn{}, 10.0, 1, shouldCancel, {}, k_Limit);
  if(cancel)
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
    REQUIRE(shouldCancel.load());
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().front().code == -28892));
  }
  REQUIRE((output.writeCount() == 2));
  REQUIRE((output.getValue(4) == 0));
  REQUIRE((output.getValue(7) == 71));
  const auto countWarnings = [&](int32 code) {
    return static_cast<usize>(std::count_if(result.warnings().begin(), result.warnings().end(), [code](const Warning& warning) { return warning.code == code; }));
  };
  REQUIRE((countWarnings(-28803) == 1));
  const auto clipped = std::ranges::find(result.warnings(), -28803, &Warning::code);
  REQUIRE((clipped->message.find("clipped 1 finite value") != std::string::npos));
  REQUIRE((clipped->message.find("Partial") != std::string::npos));
  REQUIRE((countWarnings(-28893) == second.readCount()));
  REQUIRE((countWarnings(-28894) == output.writeCount()));
  REQUIRE((result.warnings().size() == second.readCount() + output.writeCount() + 1));
  REQUIRE((output.getTupleShape() == shape));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: X-tiled transfers retain warnings", "[NXImageProcessing][Issue1874][CurvatureFlowImageFilter]")
{
  enum class Exit : uint8
  {
    Success,
    HaloReadFailure,
    OutputWriteFailure,
    CancelAfterWrite
  };
  const auto exit = GENERATE(Exit::Success, Exit::HaloReadFailure, Exit::OutputWriteFailure, Exit::CancelAfterWrite);
  CAPTURE(exit);
  const bool failRead = exit == Exit::HaloReadFailure;
  const bool failWrite = exit == Exit::OutputWriteFailure;
  const bool cancel = exit == Exit::CancelAfterWrite;

  // Use resident forwarding stores to inject diagnostics into the real X-tile transfers.
  constexpr usize k_Width = 5;
  constexpr usize k_Height = 3;
  const ShapeType shape{1, k_Height, k_Width};
  DataStore<uint8> input(shape, ShapeType{1}, uint8{0});
  const std::vector<uint8> field{0, 0, 0, 0, 0, 0, 100, 100, 100, 100, 0, 100, 100, 100, 100};
  const auto copyResult = input.copyFromBuffer(0, field);
  SIMPLNX_RESULT_REQUIRE_VALID(copyResult);
  CurvatureFlowForwardingStore<float64> first(shape);
  CurvatureFlowForwardingStore<float64> second(shape);
  CurvatureFlowForwardingStore<uint8> output(shape);
  first.warnOnReads();
  output.warnOnWrites();
  output.setValue(6, uint8{255});
  output.setValue(7, uint8{255});
  std::atomic_bool shouldCancel{false};
  if(failRead)
  {
    first.failReadAt(2); // The second row of the first halo fails after the first row warned.
  }
  if(failWrite)
  {
    output.failWriteAt(5); // The output tile after the clipped center fails.
  }
  if(cancel)
  {
    output.cancelOnWrite(4, shouldCancel); // The clipped tile finishes its write before cancellation.
  }

  constexpr usize k_Limit = image_processing::detail::k_FiniteDifference2DFixedStateBytes + (14 * sizeof(float64));
  const auto plan = image_processing::detail::BuildFiniteDifference2DBufferPlan(k_Width, k_Height, 1, sizeof(float64), k_Limit);
  REQUIRE(plan.valid);
  REQUIRE((plan.core_cols == 2));
  REQUIRE((plan.core_rows == 1));
  const auto result = image_processing::ApplyFiniteDifference2DBounded<uint8, image_processing::detail::CurvatureFlowFn, float64, true, image_processing::detail::ReportCurvatureFlowConversion>(
      input, output, first, second, k_Width, k_Height, {1.0, 1.0, 1.0}, image_processing::detail::CurvatureFlowFn{}, 10.0, 1, shouldCancel, {}, k_Limit);
  if(failRead || failWrite)
  {
    SIMPLNX_RESULT_REQUIRE_INVALID(result);
    REQUIRE((result.errors().size() == 1));
    CHECK((result.errors().front().code == (failRead ? -28892 : -28891)));
    const auto& message = result.errors().front().message;
    CHECK((message.find(failRead ? "Injected delayed Curvature Flow input transfer failure." : "Injected Curvature Flow output transfer failure.") != std::string::npos));
    if(failRead)
    {
      CHECK((message.find("scratch") != std::string::npos));
    }
  }
  else
  {
    SIMPLNX_RESULT_REQUIRE_VALID(result);
  }

  // Three X tiles each read 2, 3, and 2 halo rows for the three Y rows.
  const usize expectedReads = failRead ? 2 : 21;
  usize expectedWrites = 9;
  if(failRead)
  {
    expectedWrites = 0;
  }
  else if(failWrite)
  {
    expectedWrites = 5;
  }
  else if(cancel)
  {
    expectedWrites = 4;
  }
  // One-cell halos cover X ranges [0,3), [1,5), and [3,5). The first and last Y cores need two source rows.
  std::vector<std::pair<usize, usize>> expectedReadRanges{{0, 3},  {5, 3}, {1, 4}, {6, 4},  {3, 2}, {8, 2},  {0, 3}, {5, 3},  {10, 3}, {1, 4}, {6, 4},
                                                          {11, 4}, {3, 2}, {8, 2}, {13, 2}, {5, 3}, {10, 3}, {6, 4}, {11, 4}, {8, 2},  {13, 2}};
  std::vector<std::pair<usize, usize>> expectedWriteRanges{{0, 2}, {2, 2}, {4, 1}, {5, 2}, {7, 2}, {9, 1}, {10, 2}, {12, 2}, {14, 1}};
  expectedReadRanges.resize(expectedReads);
  expectedWriteRanges.resize(expectedWrites);
  CHECK((first.readRanges() == expectedReadRanges));
  CHECK((output.writeRanges() == expectedWriteRanges));
  CHECK((shouldCancel.load() == cancel));
  // At (1, 1), the independently derived update is -125. A time step of 10 clips 100 - 1250 to zero.
  CHECK((output.getValue(6) == (failRead ? 255 : 0)));
  if(failRead || failWrite || cancel)
  {
    CHECK((output.getValue(7) == 255));
  }

  const auto countWarnings = [&](int32 code, const std::string& message) {
    return static_cast<usize>(std::count_if(result.warnings().begin(), result.warnings().end(), [&](const Warning& warning) { return warning.code == code && warning.message == message; }));
  };
  const usize expectedClipping = failRead ? 0 : 1;
  CHECK((countWarnings(-28893, "Injected Curvature Flow read warning.") == expectedReads));
  CHECK((countWarnings(-28894, "Injected Curvature Flow write warning.") == expectedWrites));
  CHECK(static_cast<usize>(std::count_if(result.warnings().begin(), result.warnings().end(), [](const Warning& warning) { return warning.code == -28803; })) == expectedClipping);
  CHECK((result.warnings().size() == expectedReads + expectedWrites + expectedClipping));
}

// -----------------------------------------------------------------------------
// (1) Preflight guards: a multi-component input is rejected; a valid scalar input produces a
//     SameAsInputType output array (unlike GradientMagnitude's fixed float32, CurvatureFlow preserves the input type).
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: preflight guards", "[NXImageProcessing][CurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  SECTION("multi-component rejected")
  {
    DataStructure dataStructure;
    const DataPath vecPath = rt::BuildThreeComponentImage(dataStructure);
    const DataPath geomPath = vecPath.getParent().getParent();
    CurvFilterType filter;
    Arguments args;
    args.insertOrAssign(CurvFilterType::k_InputImageGeomPath_Key, std::make_any<DataPath>(geomPath));
    args.insertOrAssign(CurvFilterType::k_InputImageDataPath_Key, std::make_any<DataPath>(vecPath));
    args.insertOrAssign(CurvFilterType::k_OutputImageArrayName_Key, std::make_any<std::string>("Output"));
    args.insertOrAssign(CurvFilterType::k_TimeStep_Key, std::make_any<float64>(0.05));
    args.insertOrAssign(CurvFilterType::k_NumberOfIterations_Key, std::make_any<uint32>(5u));
    const auto result = filter.preflight(dataStructure, args);
    SIMPLNX_RESULT_REQUIRE_INVALID(result.output_actions);
    REQUIRE(result.output_actions.errors().front().code == filter_parameter::constants::k_ValidateTupleShapeValue);
  }
  SECTION("scalar input creates a SameAsInputType output")
  {
    DataStructure dataStructure;
    const std::vector<uint8> field = rt::MakeWrappedRamp<uint8>(6, 6, 1);
    const DataPath inputPath = rt::BuildImageFromPattern<uint8>(dataStructure, 6, 6, 1, field);
    CurvFilterType filter;
    RunCurvatureFlow(filter, dataStructure, inputPath, 0.05, 5u);
    const DataPath outputPath({"Image Geometry", "CellData", "Output"});
    REQUIRE(dataStructure.getDataRefAs<IDataArray>(outputPath).getDataType() == DataType::uint8);
  }
}

// -----------------------------------------------------------------------------
// ITK-sourced real-image golden -- duplicates ITKCurvatureFlowImageTest.cpp on our ITK-free filter (RA-Float.nrrd ->
// float32, SameAsInput). The durable golden is a committed baseline at a tolerance of 0.0001 via
// ip_golden::CompareImages. The helper pins ForceInCore.
//   defaults: the filter defaults (TimeStep 0.05, NumberOfIterations 5). They agree with the ITK defaults.
//   longer:   TimeStep 0.1, NumberOfIterations 10.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: ITK real-image golden (defaults)", "[NXImageProcessing][ItkGolden][CurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<CurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_CurvatureFlowImageFilter_defaults.nrrd", /*tolerance=*/0.0001);
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: ITK real-image golden (longer)", "[NXImageProcessing][ItkGolden][CurvatureFlowImageFilter]")
{
  rt::RunDistanceMapItkGoldenBaseline<CurvatureFlowImageFilter>("RA-Float.nrrd", "BasicFilters_CurvatureFlowImageFilter_longer.nrrd", /*tolerance=*/0.0001, [](Arguments& args) {
    args.insertOrAssign(CurvatureFlowImageFilter::k_TimeStep_Key, std::make_any<float64>(0.1));
    args.insertOrAssign(CurvatureFlowImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(10u));
  });
}

// -----------------------------------------------------------------------------
// Zero iterations copies the original Float32 values.
// -----------------------------------------------------------------------------
TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: zero iterations is a no-op", "[NXImageProcessing][CurvatureFlowImageFilter]")
{
  unit_test::LoadPlugins();
  const unit_test::PreferencesSentinel prefsSentinel(nx::core::DataStorageMode::ForceInCore, 0);

  constexpr usize k_Dx = 8;
  constexpr usize k_Dy = 8;
  constexpr usize k_Dz = 8;
  DataStructure dataStructure;
  const DataPath inputPath = rt::BuildImageFromPattern<float32>(dataStructure, k_Dx, k_Dy, k_Dz, rt::MakeWrappedRamp<float32>(k_Dx, k_Dy, k_Dz));
  CurvFilterType filter;
  RunCurvatureFlow(filter, dataStructure, inputPath, /*timeStep=*/0.05, /*numberOfIterations=*/0u);

  const DataPath outputPath({"Image Geometry", "CellData", "Output"});
  rt::RequireExact<float32>(dataStructure.getDataRefAs<IDataArray>(outputPath), dataStructure.getDataRefAs<IDataArray>(inputPath));
}

TEST_CASE("NXImageProcessing::CurvatureFlowImageFilter: resident integration feeds quantitative gradient", "[NXImageProcessing][ImageFilterIntegration][Issue1874][CurvatureFlowImageFilter]")
{
  const auto scenario = GENERATE(from_range(unit_test::SelectAlgorithmTestScenariosForInMemoryStores()));
  unit_test::AlgorithmTestScope scope(scenario);
  const bool step = GENERATE(false, true);
  CAPTURE(step, scenario);
  std::vector<float32> original(usize{16} * 4, 4);
  if(step)
  {
    for(usize index = 0; index < original.size(); ++index)
    {
      original[index] = index % 16 < 8 ? 0 : 1;
    }
  }
  DataStructure dataStructure;
  const auto input = recon_test::BuildImageFromPattern<float32>(dataStructure, 16, 4, 1, original);
  image_integration::SetGeometry(dataStructure);
  REQUIRE((image_integration::Read<float32>(dataStructure, input, {1, 4, 16}, scope) == original));
  const CurvatureFlowImageFilter filter;
  auto args = image_integration::ImageArguments(filter, input, "Smoothed");
  args.insertOrAssign(CurvatureFlowImageFilter::k_NumberOfIterations_Key, std::make_any<uint32>(1));
  args.insertOrAssign(CurvatureFlowImageFilter::k_TimeStep_Key, std::make_any<float64>(0.125));
  image_integration::ExecuteChecked(filter, dataStructure, args);
  const auto smoothed = input.replaceName("Smoothed");
  const auto values = image_integration::Read<float32>(dataStructure, smoothed, {1, 4, 16}, scope);
  const GradientMagnitudeImageFilter gradient;
  args = image_integration::ImageArguments(gradient, smoothed, "Gradient");
  args.insertOrAssign(GradientMagnitudeImageFilter::k_UseImageSpacing_Key, std::make_any<bool>(true));
  image_integration::Execute(gradient, dataStructure, args, scope);
  const auto edges = image_integration::Read<float32>(dataStructure, input.replaceName("Gradient"), {1, 4, 16}, scope);
  for(usize row = 0; row < 4; ++row)
  {
    for(usize column = 0; column < 16; ++column)
    {
      const usize index = (row * 16) + column;
      CAPTURE(column, row);
      REQUIRE(std::isfinite(values[index]));
      REQUIRE(std::isfinite(edges[index]));
      if(!step)
      {
        REQUIRE((values[index] == Approx(4).margin(1.0e-6)));
        REQUIRE((std::abs(edges[index]) <= 1.0e-6));
      }
      else
      {
        // A planar step has zero transverse curvature. Its X central differences are 0.5 at columns 7 and 8.
        REQUIRE((values[index] == Approx(original[index]).margin(1.0e-6)));
        const float32 expectedGradient = (column == 7 || column == 8) ? 0.5F : 0.0F;
        REQUIRE((edges[index] == Approx(expectedGradient).margin(1.0e-6)));
      }
    }
  }
  REQUIRE((image_integration::Read<float32>(dataStructure, smoothed, {1, 4, 16}, scope) == values));
  REQUIRE((image_integration::Read<float32>(dataStructure, input, {1, 4, 16}, scope) == original));
  image_integration::CheckGeometry(dataStructure, {16, 4, 1});
  unit_test::CheckArraysInheritTupleDims(dataStructure);
}
