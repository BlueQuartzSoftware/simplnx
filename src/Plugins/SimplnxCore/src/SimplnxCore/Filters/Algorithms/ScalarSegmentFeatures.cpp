#include "ScalarSegmentFeatures.hpp"

#include <algorithm>
#include <memory>
#include <type_traits>

#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/DataStructure/Geometry/IGridGeometry.hpp"
#include "simplnx/Filter/Actions/CreateArrayAction.hpp"
#include "simplnx/Utilities/AlgorithmDispatch.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

using namespace nx::core;

namespace
{
constexpr int64 k_IncorrectInputArray = -600;
constexpr int64 k_MissingInputArray = -601;
constexpr int64 k_MissingOrIncorrectGoodVoxelsArray = -602;

/**
 * @brief Finds the buffer slot that holds a slice.
 * @param bufferedSliceZ Z index of the slice in each slot.
 * @param z Z index of the slice to find.
 * @return The slot index, or -1 when no slot holds the slice.
 */
int FindBufferedSlice(const std::array<int64, 2>& bufferedSliceZ, int64 z)
{
  if(bufferedSliceZ[0] == z)
  {
    return 0;
  }
  return bufferedSliceZ[1] == z ? 1 : -1;
}

/**
 * @class TSpecificCompareFunctorBool
 * @brief Compares resident Boolean values for exact equality.
 */
class TSpecificCompareFunctorBool : public SegmentFeatures::CompareFunctor
{
public:
  using DataArrayType = BoolArrayType;
  TSpecificCompareFunctorBool(const TSpecificCompareFunctorBool&) = delete;
  TSpecificCompareFunctorBool(TSpecificCompareFunctorBool&&) noexcept = delete;
  TSpecificCompareFunctorBool& operator=(const TSpecificCompareFunctorBool&) = delete;
  TSpecificCompareFunctorBool& operator=(TSpecificCompareFunctorBool&&) noexcept = delete;

  /**
   * @brief Initializes the resident Boolean comparator.
   * @param data Supplies Boolean values.
   * @param length Exclusive upper bound for valid indexes.
   * @pre data identifies a BoolArray and outlives this comparator.
   */
  TSpecificCompareFunctorBool(IDataArray* data, int64 length)
  : m_Length(length)
  , m_Data(dynamic_cast<DataArrayType*>(data))
  {
  }
  TSpecificCompareFunctorBool() = default;
  ~TSpecificCompareFunctorBool() override = default;

  /**
   * @brief Tests two Boolean values for equality.
   * @param index First flat value index.
   * @param neighIndex Neighbor flat value index.
   * @return True when both indexes are in range and values are equal.
   * @pre index and neighIndex are nonnegative.
   */
  bool compare(int64 index, int64 neighIndex) override
  {
    if(index >= m_Length || neighIndex >= m_Length)
    {
      return false;
    }
    return (*m_Data)[neighIndex] == (*m_Data)[index];
  }

private:
  int64 m_Length = 0;
  DataArrayType* m_Data = nullptr;
};

/**
 * @class TSpecificCompareFunctor
 * @brief Compares resident scalar values in their native type.
 * @tparam T Specifies the scalar value type.
 *
 * The buffered CCL compares preloaded slice values; this fallback preserves
 * native typed behavior outside that window. The int64 difference uses unsigned
 * arithmetic. Other signed differences must be representable in their native type.
 */
template <class T>
class TSpecificCompareFunctor : public SegmentFeatures::CompareFunctor
{
public:
  TSpecificCompareFunctor(const TSpecificCompareFunctor&) = delete;
  TSpecificCompareFunctor(TSpecificCompareFunctor&&) noexcept = delete;
  TSpecificCompareFunctor& operator=(const TSpecificCompareFunctor&) = delete;
  TSpecificCompareFunctor& operator=(TSpecificCompareFunctor&&) noexcept = delete;

  using DataArrayType = DataArray<T>;
  using DataStoreType = AbstractDataStore<T>;

  /**
   * @brief Initializes the resident typed comparator.
   * @param data Supplies scalar values.
   * @param length Exclusive upper bound for valid indexes.
   * @param tolerance Maximum native-type difference.
   * @pre data has type T and outlives this comparator.
   */
  TSpecificCompareFunctor(IDataArray* data, int64 length, T tolerance)
  : m_Length(length)
  , m_Tolerance(tolerance)
  , m_Data(data->template getIDataStoreRefAs<DataStoreType>())
  {
  }
  TSpecificCompareFunctor() = default;
  ~TSpecificCompareFunctor() override = default;

  /**
   * @brief Tests the native-type absolute difference.
   * @param index First flat value index.
   * @param neighIndex Neighbor flat value index.
   * @return True when both indexes are in range and their difference is within tolerance.
   * @pre index and neighIndex are nonnegative.
   * @pre Signed differences for types other than int64 are representable in T.
   */
  bool compare(int64 index, int64 neighIndex) override
  {
    if(index >= m_Length || neighIndex >= m_Length)
    {
      return false;
    }

    if constexpr(std::is_same_v<T, int64>)
    {
      const int64 value = m_Data[index];
      const int64 neighborValue = m_Data[neighIndex];
      // Order the signed values before unsigned subtraction. Modular arithmetic
      // then gives the exact difference even when the values span zero.
      const uint64 difference = value >= neighborValue ? static_cast<uint64>(value) - static_cast<uint64>(neighborValue) : static_cast<uint64>(neighborValue) - static_cast<uint64>(value);
      return m_Tolerance >= 0 && difference <= static_cast<uint64>(m_Tolerance);
    }

    if(m_Data[index] >= m_Data[neighIndex])
    {
      return (m_Data[index] - m_Data[neighIndex]) <= m_Tolerance;
    }
    return (m_Data[neighIndex] - m_Data[index]) <= m_Tolerance;
  }

private:
  int64 m_Length = 0;
  T m_Tolerance = static_cast<T>(0);
  DataStoreType& m_Data;
};

/**
 * @struct FillScalarSliceBufferFunctor
 * @brief Bulk-reads one scalar slice and preserves 64-bit integer precision.
 */
struct FillScalarSliceBufferFunctor
{
  /**
   * @brief Reads one scalar slice into the selected LRU slot.
   * @tparam T Specifies the scalar input type.
   * @param dataArray Supplies scalar values.
   * @param baseIndex First flat source value.
   * @param sliceSize Number of values to read.
   * @param buffer Receives values that fit float64.
   * @param integerBuffer Receives exact, ordered 64-bit integer values.
   * @param bufferOffset First destination-buffer index.
   * @return Source bulk-read result.
   * @pre baseIndex is nonnegative.
   * @pre Source and destination ranges contain sliceSize values.
   */
  template <typename T>
  Result<> operator()(IDataArray* dataArray, int64 baseIndex, usize sliceSize, std::vector<float64>& buffer, std::vector<uint64>& integerBuffer, usize bufferOffset)
  {
    auto& store = dataArray->template getIDataStoreRefAs<AbstractDataStore<T>>();
    // A raw buffer provides contiguous storage for every dispatched type.
    auto tempBuffer = std::make_unique<T[]>(sliceSize);
    auto readResult = store.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<T>(tempBuffer.get(), sliceSize));
    if(readResult.invalid())
    {
      return readResult;
    }
    for(usize i = 0; i < sliceSize; i++)
    {
      if constexpr(std::is_same_v<T, int64>)
      {
        // Map [INT64_MIN, INT64_MAX] to [0, UINT64_MAX] without signed arithmetic.
        // This constant offset preserves ordering and absolute differences.
        integerBuffer[bufferOffset + i] = static_cast<uint64>(tempBuffer[i]) ^ (uint64{1} << 63);
      }
      else if constexpr(std::is_same_v<T, uint64>)
      {
        integerBuffer[bufferOffset + i] = tempBuffer[i];
      }
      else
      {
        buffer[bufferOffset + i] = static_cast<float64>(tempBuffer[i]);
      }
    }
    return {};
  }
};
} // namespace

ScalarSegmentFeatures::ScalarSegmentFeatures(DataStructure& dataStructure, ScalarSegmentFeaturesInputValues* inputValues, const std::atomic_bool& shouldCancel,
                                             const IFilter::MessageHandler& mesgHandler)
: SegmentFeatures(dataStructure, shouldCancel, mesgHandler)
, m_InputValues(inputValues)
{
  setPeriodic(inputValues->is_periodic);
}

ScalarSegmentFeatures::~ScalarSegmentFeatures() noexcept = default;

Result<> ScalarSegmentFeatures::operator()()
{
  setNeighborScheme(m_InputValues->neighbor_scheme);
  if(m_InputValues->use_mask)
  {
    try
    {
      m_GoodVoxels = mask_compare_utilities::InstantiateMaskCompare(getDataStructure(), m_InputValues->mask_array_path);
    } catch(const std::out_of_range& exception)
    {
      // Direct algorithm callers can bypass filter path and type validation.
      std::string message = fmt::format("Mask Array DataPath does not exist or is not of the correct type (Bool | UInt8) {}", m_InputValues->mask_array_path.toString());
      return MakeErrorResult(-54110, message);
    }
  }

  auto* gridGeomPtr = getDataStructure().getDataAs<IGridGeometry>(m_InputValues->image_geometry_path);

  m_FeatureIdsArray = getDataStructure().getDataAs<Int32ArrayType>(m_InputValues->feature_ids_array_path);

  auto* inputDataArrayPtr = getDataStructure().getDataAs<IDataArray>(m_InputValues->input_data_path);
  m_InputDataArray = inputDataArrayPtr;
  auto inDataPointsResult = ResolveTupleCount(inputDataArrayPtr->getNumberOfTuples(), inputDataArrayPtr->getName());
  if(inDataPointsResult.invalid())
  {
    return ConvertResult(std::move(inDataPointsResult));
  }
  const usize inDataPoints = inDataPointsResult.value();
  nx::core::DataType dataType = inputDataArrayPtr->getDataType();

  switch(dataType)
  {
  case nx::core::DataType::int8: {
    m_CompareFunctor = std::make_shared<::TSpecificCompareFunctor<int8>>(inputDataArrayPtr, inDataPoints, static_cast<int8>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::uint8: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<uint8>>(inputDataArrayPtr, inDataPoints, static_cast<uint8>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::boolean: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctorBool>(inputDataArrayPtr, inDataPoints);
    break;
  }
  case nx::core::DataType::int16: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<int16>>(inputDataArrayPtr, inDataPoints, static_cast<int16>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::uint16: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<uint16>>(inputDataArrayPtr, inDataPoints, static_cast<uint16>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::int32: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<int32>>(inputDataArrayPtr, inDataPoints, static_cast<int32>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::uint32: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<uint32>>(inputDataArrayPtr, inDataPoints, static_cast<uint32>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::int64: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<int64>>(inputDataArrayPtr, inDataPoints, static_cast<int64>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::uint64: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<uint64>>(inputDataArrayPtr, inDataPoints, static_cast<uint64>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::float32: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<float32>>(inputDataArrayPtr, inDataPoints, static_cast<float32>(m_InputValues->scalar_tolerance));
    break;
  }
  case nx::core::DataType::float64: {
    m_CompareFunctor = std::make_shared<TSpecificCompareFunctor<float64>>(inputDataArrayPtr, inDataPoints, static_cast<float64>(m_InputValues->scalar_tolerance));
    break;
  }
  default:
    break;
  }
  if(inputDataArrayPtr->getNumberOfComponents() != 1)
  {
    m_CompareFunctor = std::make_shared<SegmentFeatures::CompareFunctor>();
  }

  SizeVec3Type udims = gridGeomPtr->getDimensions();
  allocateSliceBuffers(static_cast<int64>(udims[0]), static_cast<int64>(udims[1]));

  auto& featureIdsStore = m_FeatureIdsArray->getDataStoreRef();
  const auto* maskArrayPtr = m_InputValues->use_mask ? getDataStructure().getDataAs<IDataArray>(m_InputValues->mask_array_path) : nullptr;
  const bool usesOutOfCoreInput = IsOutOfCore(*m_InputDataArray) || (maskArrayPtr != nullptr && IsOutOfCore(*maskArrayPtr));
  Result<> segmentResult = executeCCL(gridGeomPtr, featureIdsStore, usesOutOfCoreInput);

  deallocateSliceBuffers();

  if(segmentResult.invalid())
  {
    return segmentResult;
  }
  if(getShouldCancel())
  {
    return {};
  }

  if(getFoundFeatures() < 1)
  {
    return MakeErrorResult(-87000, "No Features were detected: no Cell was eligible to seed a Feature. Every Cell is excluded by the Mask.");
  }

  // Final feature IDs include positive labels and the reserved zero tuple.
  const usize featureRows = static_cast<usize>(getFoundFeatures()) + 1;
  auto& cellFeaturesAM = getDataStructure().getDataRefAs<AttributeMatrix>(m_InputValues->cell_feature_attribute_matrix_path);
  const bool reuseActive = cellFeaturesAM.getNumberOfTuples().has_value();
  auto resizeResult = MergeResults(std::move(segmentResult), cellFeaturesAM.resizeTuples({featureRows}));
  if(resizeResult.invalid())
  {
    return resizeResult;
  }

  // The creation action fills a new store with ones. A repeated run can reuse an existing store.
  auto& active = getDataStructure().getDataRefAs<UInt8ArrayType>(m_InputValues->active_array_path);
  if(reuseActive)
  {
    active.fill(1);
  }
  active[0] = 0;

  // A deterministic permutation improves adjacent-feature color contrast.
  if(m_InputValues->randomize_feature_ids)
  {
    return MergeResults(std::move(resizeResult), randomizeFeatureIds(m_FeatureIdsArray, featureRows));
  }

  return resizeResult;
}

bool ScalarSegmentFeatures::isValidVoxel(int64 point) const
{
  if(m_UseSliceBuffers)
  {
    const int64 iz = point / m_BufSliceSize;
    const int slot = FindBufferedSlice(m_BufferedSliceZ, iz);
    if(slot >= 0)
    {
      const usize off = static_cast<usize>(slot) * static_cast<usize>(m_BufSliceSize) + static_cast<usize>(point - iz * m_BufSliceSize);
      return !m_InputValues->use_mask || m_MaskBuffer[off] != 0;
    }
    return false;
  }

  // Direct fallback supports calls outside buffered CCL execution.
  if(m_InputValues->use_mask && !m_GoodVoxels->isTrue(point))
  {
    return false;
  }
  return true;
}

bool ScalarSegmentFeatures::areNeighborsSimilar(int64 point1, int64 point2) const
{
  if(m_UseSliceBuffers)
  {
    const int64 iz1 = point1 / m_BufSliceSize;
    const int slot1 = FindBufferedSlice(m_BufferedSliceZ, iz1);
    const int64 iz2 = point2 / m_BufSliceSize;
    const int slot2 = FindBufferedSlice(m_BufferedSliceZ, iz2);

    if(slot1 >= 0 && slot2 >= 0)
    {
      const usize sliceSize = static_cast<usize>(m_BufSliceSize);
      const usize off1 = static_cast<usize>(slot1) * sliceSize + static_cast<usize>(point1 - iz1 * m_BufSliceSize);
      const usize off2 = static_cast<usize>(slot2) * sliceSize + static_cast<usize>(point2 - iz2 * m_BufSliceSize);

      // Similarity also requires the candidate neighbor to pass the mask.
      if(m_InputValues->use_mask && m_MaskBuffer[off2] == 0)
      {
        return false;
      }

      if(!m_IntegerScalarBuffer.empty())
      {
        const uint64 val1 = m_IntegerScalarBuffer[off1];
        const uint64 val2 = m_IntegerScalarBuffer[off2];
        const uint64 diff = val1 >= val2 ? val1 - val2 : val2 - val1;
        return m_InputValues->scalar_tolerance >= 0 && diff <= static_cast<uint64>(m_InputValues->scalar_tolerance);
      }

      // Other scalar types use the float64 buffer.
      float64 val1 = m_ScalarBuffer[off1];
      float64 val2 = m_ScalarBuffer[off2];
      float64 diff = val1 >= val2 ? (val1 - val2) : (val2 - val1);
      return diff <= static_cast<float64>(m_InputValues->scalar_tolerance);
    }
    return false;
  }

  // Direct fallback supports calls outside buffered CCL execution.
  if(!isValidVoxel(point2))
  {
    return false;
  }
  return m_CompareFunctor->compare(point1, point2);
}

void ScalarSegmentFeatures::allocateSliceBuffers(int64 dimX, int64 dimY)
{
  m_BufSliceSize = dimX * dimY;
  const usize sliceSize = static_cast<usize>(m_BufSliceSize);
  const DataType dataType = m_InputDataArray->getDataType();
  if(dataType == DataType::int64 || dataType == DataType::uint64)
  {
    m_IntegerScalarBuffer.resize(2 * sliceSize);
  }
  else
  {
    m_ScalarBuffer.resize(2 * sliceSize);
  }
  m_MaskBuffer.resize(2 * sliceSize);
  m_BufferedSliceZ[0] = -1;
  m_BufferedSliceZ[1] = -1;
  m_BufferUseSequence = {0, 0};
  m_NextBufferUseSequence = 1;
  m_UseSliceBuffers = true;
}

void ScalarSegmentFeatures::deallocateSliceBuffers()
{
  m_UseSliceBuffers = false;
  m_ScalarBuffer = std::vector<float64>();
  m_IntegerScalarBuffer = std::vector<uint64>();
  m_MaskBuffer = std::vector<uint8>();
  m_BufferedSliceZ[0] = -1;
  m_BufferedSliceZ[1] = -1;
  m_BufferUseSequence = {0, 0};
  m_NextBufferUseSequence = 1;
}

Result<> ScalarSegmentFeatures::prepareForSlice(int64 iz, int64 /*dimX*/, int64 /*dimY*/, int64 /*dimZ*/)
{
  if(iz < 0)
  {
    m_UseSliceBuffers = false;
    return {};
  }
  if(!m_UseSliceBuffers)
  {
    return {};
  }

  int slot = FindBufferedSlice(m_BufferedSliceZ, iz);
  if(slot >= 0)
  {
    m_BufferUseSequence[static_cast<usize>(slot)] = m_NextBufferUseSequence++;
    return {};
  }
  if(m_BufferedSliceZ[0] < 0)
  {
    slot = 0;
  }
  else if(m_BufferedSliceZ[1] < 0)
  {
    slot = 1;
  }
  else
  {
    slot = m_BufferUseSequence[0] <= m_BufferUseSequence[1] ? 0 : 1;
  }

  const usize sliceSize = static_cast<usize>(m_BufSliceSize);
  const usize slotOffset = static_cast<usize>(slot) * sliceSize;
  const int64 baseIndex = iz * m_BufSliceSize;

  // Load one scalar slice into the selected LRU slot without losing integer precision.
  DataType dataType = m_InputDataArray->getDataType();
  if(dataType == DataType::boolean)
  {
    auto& store = m_InputDataArray->template getIDataStoreRefAs<AbstractDataStore<bool>>();
    // Bool dispatch uses a raw temporary because vector<bool> is not contiguous.
    auto boolBuf = std::make_unique<bool[]>(sliceSize);
    auto readResult = store.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<bool>(boolBuf.get(), sliceSize));
    if(readResult.invalid())
    {
      return readResult;
    }
    for(usize i = 0; i < sliceSize; i++)
    {
      m_ScalarBuffer[slotOffset + i] = boolBuf[i] ? 1.0 : 0.0;
    }
  }
  else
  {
    auto readResult = ExecuteDataFunctionNoBool(FillScalarSliceBufferFunctor{}, dataType, m_InputDataArray, baseIndex, sliceSize, m_ScalarBuffer, m_IntegerScalarBuffer, slotOffset);
    if(readResult.invalid())
    {
      return readResult;
    }
  }

  // Cache mask values with the scalar slice.
  if(m_InputValues->use_mask && m_GoodVoxels != nullptr)
  {
    auto& maskArray = getDataStructure().getDataRefAs<IDataArray>(m_InputValues->mask_array_path);
    if(maskArray.getDataType() == DataType::uint8)
    {
      auto& typedStore = maskArray.getIDataStoreRefAs<AbstractDataStore<uint8>>();
      auto readResult = typedStore.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<uint8>(m_MaskBuffer.data() + slotOffset, sliceSize));
      if(readResult.invalid())
      {
        return readResult;
      }
    }
    else if(maskArray.getDataType() == DataType::boolean)
    {
      // Bool mask input needs a contiguous temporary buffer.
      auto& typedStore = maskArray.getIDataStoreRefAs<AbstractDataStore<bool>>();
      auto boolBuf = std::make_unique<bool[]>(sliceSize);
      auto readResult = typedStore.copyIntoBuffer(static_cast<usize>(baseIndex), nonstd::span<bool>(boolBuf.get(), sliceSize));
      if(readResult.invalid())
      {
        return readResult;
      }
      for(usize i = 0; i < sliceSize; i++)
      {
        m_MaskBuffer[slotOffset + i] = boolBuf[i] ? 1 : 0;
      }
    }
    else
    {
      return MakeErrorResult(-54111, "ScalarSegmentFeatures mask storage must be Bool or UInt8.");
    }
  }
  else
  {
    std::fill(m_MaskBuffer.begin() + static_cast<std::ptrdiff_t>(slotOffset), m_MaskBuffer.begin() + static_cast<std::ptrdiff_t>(slotOffset) + static_cast<std::ptrdiff_t>(sliceSize),
              static_cast<uint8>(1));
  }

  m_BufferedSliceZ[slot] = iz;
  m_BufferUseSequence[static_cast<usize>(slot)] = m_NextBufferUseSequence++;
  return {};
}
