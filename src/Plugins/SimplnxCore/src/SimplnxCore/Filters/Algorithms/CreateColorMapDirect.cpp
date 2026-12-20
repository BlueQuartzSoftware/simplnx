#include "CreateColorMapDirect.hpp"

#include "CreateColorMap.hpp"

#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataStore.hpp"
#include "simplnx/Utilities/ColorTableUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/ParallelDataAlgorithm.hpp"

#include <array>
#include <type_traits>

using namespace nx::core;

namespace
{
// A control point stores scalar position and RGB components.
constexpr usize k_ControlPointCompSize = 4;
constexpr usize k_ColorComponentCount = 3;

/**
 * @class AbstractStoreAccess
 * @brief Accesses scalar, mask, and RGB values through DataStore methods.
 * @tparam T Specifies the scalar input type.
 *
 * This direct fallback accesses DataStore instances in parallel and has no
 * general thread-safety guarantee.
 */
template <typename T>
class AbstractStoreAccess
{
public:
  AbstractStoreAccess(const AbstractDataStore<T>& arrayStore, UInt8AbstractDataStoreType& colorStore, const IDataArray* maskArray)
  : m_ArrayStore(arrayStore)
  , m_ColorStore(colorStore)
  , m_MaskArray(maskArray)
  {
    if(maskArray != nullptr)
    {
      if(maskArray->getDataType() == DataType::boolean)
      {
        m_BoolMaskStore = &maskArray->getIDataStoreRefAs<AbstractDataStore<bool>>();
      }
      else if(maskArray->getDataType() == DataType::uint8)
      {
        m_UInt8MaskStore = &maskArray->getIDataStoreRefAs<AbstractDataStore<uint8>>();
      }
    }
  }

  T inputValue(usize index) const
  {
    return m_ArrayStore[index];
  }

  template <typename MaskType>
  bool maskValue(usize index) const
  {
    if constexpr(std::is_same_v<MaskType, bool>)
    {
      return (*m_BoolMaskStore)[index];
    }
    else
    {
      return (*m_UInt8MaskStore)[index] != 0;
    }
  }

  void setColor(usize index, uint8 red, uint8 green, uint8 blue) const
  {
    m_ColorStore.setComponent(index, 0, red);
    m_ColorStore.setComponent(index, 1, green);
    m_ColorStore.setComponent(index, 2, blue);
  }

  const IDataArray* maskArray() const
  {
    return m_MaskArray;
  }

private:
  const AbstractDataStore<T>& m_ArrayStore;
  UInt8AbstractDataStoreType& m_ColorStore;
  const IDataArray* m_MaskArray = nullptr;
  const AbstractDataStore<bool>* m_BoolMaskStore = nullptr;
  const AbstractDataStore<uint8>* m_UInt8MaskStore = nullptr;
};

/**
 * @class ContiguousStoreAccess
 * @brief Accesses scalar, mask, and RGB values through raw pointers.
 * @tparam T Specifies the scalar input type.
 *
 * Raw pointers avoid DataStore access during parallel mapping.
 */
template <typename T>
class ContiguousStoreAccess
{
public:
  ContiguousStoreAccess(const DataStore<T>& arrayStore, UInt8DataStoreType& colorStore, const IDataArray* maskArray, const BoolDataStoreType* boolMaskStore, const UInt8DataStoreType* uint8MaskStore)
  : m_ArrayData(arrayStore.data())
  , m_ColorData(colorStore.data())
  , m_MaskArray(maskArray)
  , m_BoolMaskData(boolMaskStore == nullptr ? nullptr : boolMaskStore->data())
  , m_UInt8MaskData(uint8MaskStore == nullptr ? nullptr : uint8MaskStore->data())
  {
  }

  T inputValue(usize index) const
  {
    return m_ArrayData[index];
  }

  template <typename MaskType>
  bool maskValue(usize index) const
  {
    if constexpr(std::is_same_v<MaskType, bool>)
    {
      return m_BoolMaskData[index];
    }
    else
    {
      return m_UInt8MaskData[index] != 0;
    }
  }

  void setColor(usize index, uint8 red, uint8 green, uint8 blue) const
  {
    const usize colorIndex = index * k_ColorComponentCount;
    m_ColorData[colorIndex] = red;
    m_ColorData[colorIndex + 1] = green;
    m_ColorData[colorIndex + 2] = blue;
  }

  const IDataArray* maskArray() const
  {
    return m_MaskArray;
  }

private:
  const T* m_ArrayData = nullptr;
  uint8* m_ColorData = nullptr;
  const IDataArray* m_MaskArray = nullptr;
  const bool* m_BoolMaskData = nullptr;
  const uint8* m_UInt8MaskData = nullptr;
};

/**
 * @class CreateColorMapImpl
 * @brief Computes RGB values in parallel using either contiguous or abstract data access.
 * @tparam T Specifies the scalar input type.
 * @tparam DataAccess Specifies scalar, mask, and RGB access operations.
 *
 * The constructor finds the scalar range before parallel mapping. Unsupported
 * mask types do not invoke a conversion.
 */
template <typename T, typename DataAccess>
class CreateColorMapImpl
{
public:
  CreateColorMapImpl(DataAccess dataAccess, usize numTuples, const std::vector<float64>& binPoints, const std::vector<float32>& controlPoints, int numControlColors,
                     const std::vector<uint8>& invalidColor)
  : m_DataAccess(dataAccess)
  , m_BinPoints(binPoints)
  , m_NumControlColors(numControlColors)
  , m_ControlPoints(controlPoints)
  , m_InvalidColor(invalidColor)
  {
    color_table_utilities::FiniteScalarRange<T> range;
    for(usize i = 0; i < numTuples; ++i)
    {
      range.add(m_DataAccess.inputValue(i));
    }
    const auto [minimum, maximum] = range.values();
    m_ArrayMin = minimum;
    m_ArrayMax = maximum;
  }

  template <typename K>
  void convert(usize start, usize end) const
  {
    const IDataArray* maskArrayPtr = m_DataAccess.maskArray();

    for(usize i = start; i < end; i++)
    {
      if(maskArrayPtr != nullptr && !m_DataAccess.template maskValue<K>(i))
      {
        m_DataAccess.setColor(i, m_InvalidColor[0], m_InvalidColor[1], m_InvalidColor[2]);
        continue;
      }

      const float64 normalizedValue = color_table_utilities::NormalizeValue(m_DataAccess.inputValue(i), m_ArrayMin, m_ArrayMax);
      const std::array<uint8, 3> rgb = color_table_utilities::ComputeRgbFromControlPoints(normalizedValue, m_BinPoints, m_ControlPoints, static_cast<usize>(m_NumControlColors));
      m_DataAccess.setColor(i, rgb[0], rgb[1], rgb[2]);
    }
  }

  void operator()(const Range& range) const
  {
    const IDataArray* maskArrayPtr = m_DataAccess.maskArray();
    if(maskArrayPtr != nullptr)
    {
      if(maskArrayPtr->getDataType() == DataType::boolean)
      {
        convert<bool>(range.min(), range.max());
      }
      else if(maskArrayPtr->getDataType() == DataType::uint8)
      {
        convert<uint8>(range.min(), range.max());
      }
    }
    else
    {
      convert<bool>(range.min(), range.max());
    }
  }

private:
  DataAccess m_DataAccess;
  const std::vector<float64>& m_BinPoints;
  T m_ArrayMin{};
  T m_ArrayMax{};
  int m_NumControlColors;
  const std::vector<float32>& m_ControlPoints;
  const std::vector<uint8>& m_InvalidColor;
};

/**
 * @struct GenerateColorArrayFunctor
 * @brief Adapts runtime scalar types to direct RGB generation.
 */
struct GenerateColorArrayFunctor
{
  /**
   * @brief Generates RGB values for one scalar type.
   * @tparam ScalarType Specifies the scalar input type.
   * @param dataStructure Provides selected arrays.
   * @param inputValues Specifies validated color-map settings.
   * @param controlPoints Provides flattened scalar-RGB control points.
   * @return Error for an empty input array, or success after mapping.
   */
  template <typename ScalarType>
  Result<> operator()(DataStructure& dataStructure, const CreateColorMapInputValues* inputValues, const std::vector<float32>& controlPoints)
  {
    // Control points store scalar position followed by RGB components.
    const usize numControlColors = controlPoints.size() / k_ControlPointCompSize;

    std::vector<float64> binPoints = color_table_utilities::NormalizeBinPoints(controlPoints);

    auto& colorStoreRef = dataStructure.getDataRefAs<UInt8ArrayType>(inputValues->rgb_array_path).getDataStoreRef();

    const IDataArray* goodVoxelsArrayPtr = nullptr;
    if(inputValues->use_mask)
    {
      goodVoxelsArrayPtr = dataStructure.getDataAs<IDataArray>(inputValues->mask_array_path);
    }

    const auto& arrayStoreRef = dataStructure.getDataRefAs<DataArray<ScalarType>>(inputValues->selected_data_array_path).getDataStoreRef();
    auto numTuplesResult = ResolveTupleCount(arrayStoreRef.getNumberOfTuples(), "array");
    if(numTuplesResult.invalid())
    {
      return ConvertResult(std::move(numTuplesResult));
    }
    const usize numTuples = numTuplesResult.value();
    if(numTuples == 0)
    {
      return MakeErrorResult(-34381, fmt::format("Array {} is empty", inputValues->selected_data_array_path.getTargetName()));
    }

    ParallelDataAlgorithm dataAlg;
    dataAlg.setRange(0, numTuples);

    const auto* arrayStorePtr = dynamic_cast<const DataStore<ScalarType>*>(&arrayStoreRef);
    auto* colorStorePtr = dynamic_cast<UInt8DataStoreType*>(&colorStoreRef);
    const BoolDataStoreType* boolMaskStorePtr = nullptr;
    const UInt8DataStoreType* uint8MaskStorePtr = nullptr;
    bool hasContiguousMask = goodVoxelsArrayPtr == nullptr;
    if(goodVoxelsArrayPtr != nullptr && goodVoxelsArrayPtr->getDataType() == DataType::boolean)
    {
      const auto* maskArrayPtr = dynamic_cast<const BoolArrayType*>(goodVoxelsArrayPtr);
      boolMaskStorePtr = maskArrayPtr == nullptr ? nullptr : dynamic_cast<const BoolDataStoreType*>(&maskArrayPtr->getDataStoreRef());
      hasContiguousMask = boolMaskStorePtr != nullptr;
    }
    else if(goodVoxelsArrayPtr != nullptr && goodVoxelsArrayPtr->getDataType() == DataType::uint8)
    {
      const auto* maskArrayPtr = dynamic_cast<const UInt8ArrayType*>(goodVoxelsArrayPtr);
      uint8MaskStorePtr = maskArrayPtr == nullptr ? nullptr : dynamic_cast<const UInt8DataStoreType*>(&maskArrayPtr->getDataStoreRef());
      hasContiguousMask = uint8MaskStorePtr != nullptr;
    }

    if(arrayStorePtr != nullptr && colorStorePtr != nullptr && hasContiguousMask)
    {
      ContiguousStoreAccess<ScalarType> dataAccess(*arrayStorePtr, *colorStorePtr, goodVoxelsArrayPtr, boolMaskStorePtr, uint8MaskStorePtr);
      dataAlg.execute(CreateColorMapImpl<ScalarType, ContiguousStoreAccess<ScalarType>>(dataAccess, numTuples, binPoints, controlPoints, numControlColors, inputValues->invalid_color));
    }
    else
    {
      AbstractStoreAccess<ScalarType> dataAccess(arrayStoreRef, colorStoreRef, goodVoxelsArrayPtr);
      dataAlg.execute(CreateColorMapImpl<ScalarType, AbstractStoreAccess<ScalarType>>(dataAccess, numTuples, binPoints, controlPoints, numControlColors, inputValues->invalid_color));
    }
    return {};
  }
};
} // namespace

CreateColorMapDirect::CreateColorMapDirect(DataStructure& dataStructure, const IFilter::MessageHandler& msgHandler, const std::atomic_bool& shouldCancel, const CreateColorMapInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(msgHandler)
{
}

Result<> CreateColorMapDirect::operator()()
{
  const IDataArray& selectedIDataArray = m_DataStructure.getDataRefAs<IDataArray>(m_InputValues->selected_data_array_path);

  auto controlPointsResult = color_table_utilities::ExtractControlPoints(m_InputValues->preset_name);
  if(controlPointsResult.invalid())
  {
    auto error = *controlPointsResult.errors().begin();
    return MakeErrorResult(error.code, error.message);
  }
  auto controlPoints = controlPointsResult.value();
  if(controlPoints.empty())
  {
    return MakeErrorResult(-34380, fmt::format("No valid points found from preset {}", m_InputValues->preset_name));
  }
  if(controlPoints.size() < 8)
  {
    return MakeErrorResult(-34382, fmt::format("Preset '{}' must define at least 2 control colors", m_InputValues->preset_name));
  }

  // Current direct behavior does not propagate the typed generator Result.
  ExecuteDataFunction(GenerateColorArrayFunctor{}, selectedIDataArray.getDataType(), m_DataStructure, m_InputValues, controlPoints);
  return {};
}
