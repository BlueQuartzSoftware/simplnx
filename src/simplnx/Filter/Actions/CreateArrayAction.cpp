#include "CreateArrayAction.hpp"
#include <fmt/format.h>

#include <utility>

#include "simplnx/Utilities/ArrayCreationUtilities.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"

using namespace nx::core;

namespace
{
/**
 * @struct CreateArrayFunctor
 * @brief Dispatches array creation to a selected value type.
 */
struct CreateArrayFunctor
{
  /**
   * @brief Creates one dispatched numeric array.
   * @tparam T Dispatched array value type.
   * @param dataStructure Destination data structure.
   * @param tDims Row-major tuple dimensions.
   * @param cDims Component dimensions.
   * @param path Created array path.
   * @param mode Preflight or execute action mode.
   * @param dataFormat Requested storage format.
   * @param fillValue Serialized initial value.
   * @return Creation warnings or errors.
   */
  template <typename T>
  Result<> operator()(DataStructure& dataStructure, const TupleShapeType& tDims, const std::vector<usize>& cDims, const DataPath& path, IDataAction::Mode mode, const std::string& dataFormat,
                      const std::string& fillValue, const std::optional<ShapeType>& chunkShapeHint, DataStoreInitializationMode initializationMode)
  {
    return array_creation_utilities::CreateArray<T>(dataStructure, tDims.requireDimensions(), cDims, path, mode, dataFormat, fillValue, chunkShapeHint, initializationMode);
  }
};
} // namespace

namespace nx::core
{
CreateArrayAction::CreateArrayAction(DataType type, TupleShapeType tDims, const std::vector<usize>& cDims, const DataPath& path, std::string dataFormat, std::string fillValue,
                                     std::optional<ShapeType> chunkShapeHint, DataStoreInitializationMode initializationMode)
: IDataCreationAction(path)
, m_Type(type)
, m_Dims(std::move(tDims))
, m_CDims(cDims)
, m_DataFormat(std::move(dataFormat))
, m_FillValue(std::move(fillValue))
, m_ChunkShapeHint(std::move(chunkShapeHint))
, m_InitializationMode(initializationMode)
{
  if(!m_FillValue.empty())
  {
    m_InitializationMode = DataStoreInitializationMode::Default;
  }
}

CreateArrayAction::~CreateArrayAction() noexcept = default;

Result<> CreateArrayAction::apply(DataStructure& dataStructure, Mode mode) const
{
  if(!m_Dims.getNumberOfTuples().has_value())
  {
    return IArray::Declare(
        dataStructure,
        {.path = getCreatedPath(), .allocate = mode == Mode::Execute, .format = m_DataFormat, .fill = m_FillValue, .chunk_shape = m_ChunkShapeHint, .initialization = m_InitializationMode},
        IArray::ArrayType::DataArray, m_Type, m_CDims);
  }

  return ExecuteDataFunction(::CreateArrayFunctor{}, m_Type, dataStructure, m_Dims, m_CDims, getCreatedPath(), mode, m_DataFormat, m_FillValue, m_ChunkShapeHint, m_InitializationMode);
}

IDataAction::UniquePointerType CreateArrayAction::clone() const
{
  return std::make_unique<CreateArrayAction>(m_Type, m_Dims, m_CDims, getCreatedPath(), m_DataFormat, m_FillValue, m_ChunkShapeHint, m_InitializationMode);
}

DataType CreateArrayAction::type() const
{
  return m_Type;
}

const TupleShapeType& CreateArrayAction::dims() const
{
  return m_Dims;
}

const std::vector<usize>& CreateArrayAction::componentDims() const
{
  return m_CDims;
}

DataPath CreateArrayAction::path() const
{
  return getCreatedPath();
}

std::vector<DataPath> CreateArrayAction::getAllCreatedPaths() const
{
  return {getCreatedPath()};
}

std::string CreateArrayAction::fillValue() const
{
  return m_FillValue;
}

std::string CreateArrayAction::dataFormat() const
{
  return m_DataFormat;
}

const std::optional<ShapeType>& CreateArrayAction::chunkShapeHint() const
{
  return m_ChunkShapeHint;
}

DataStoreInitializationMode CreateArrayAction::initializationMode() const noexcept
{
  return m_InitializationMode;
}
} // namespace nx::core
