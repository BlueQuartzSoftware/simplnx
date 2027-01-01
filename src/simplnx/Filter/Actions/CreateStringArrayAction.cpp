#include "CreateStringArrayAction.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"

#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/core.h>

#include <utility>

using namespace nx::core;

namespace nx::core
{
CreateStringArrayAction::CreateStringArrayAction(TupleShapeType tDims, const DataPath& path, std::string initializeValue)
: IDataCreationAction(path)
, m_Dims(std::move(tDims))
, m_InitializeValue(std::move(initializeValue))
{
}

CreateStringArrayAction::~CreateStringArrayAction() noexcept = default;

Result<> CreateStringArrayAction::apply(DataStructure& dataStructure, Mode mode) const
{
  if(!m_Dims.getNumberOfTuples().has_value())
  {
    return IArray::Declare(dataStructure, {.path = getCreatedPath(), .allocate = mode == Mode::Execute, .fill = m_InitializeValue}, IArray::ArrayType::StringArray, std::nullopt, {1});
  }

  static constexpr StringLiteralType k_Prefix = "CreateStringArrayAction: ";
  auto parentPath = path().getParent();

  std::optional<DataObject::IdType> dataObjectId;

  DataObject* parentObjectPtr = nullptr;
  if(parentPath.getLength() != 0)
  {
    parentObjectPtr = dataStructure.getData(parentPath);
    if(parentObjectPtr == nullptr)
    {
      return MakeErrorResult(-6001, fmt::format("{}CreateStringArrayAction:: Parent object '{}' does not exist", k_Prefix, parentPath.toString()));
    }

    if(auto result = array_creation_utilities::ValidateTupleParent(parentObjectPtr, parentPath); result.invalid())
    {
      return result;
    }
    dataObjectId = parentObjectPtr->getId();
  }

  const auto& dims = m_Dims.requireDimensions();
  if(dims.empty())
  {
    return MakeErrorResult(-6002, fmt::format("{}CreateStringArrayAction: Tuple Shape was empty. Please set the number of tuples.", k_Prefix));
  }

  std::string name = path().getTargetName();

  const usize totalTuples = RequireTupleCount(m_Dims.getNumberOfTuples());
  const usize capacity = std::vector<std::string>().max_size();
  if(totalTuples > capacity)
  {
    return MakeErrorResult(dimension_conversion::k_StringCapacity, fmt::format("String array '{}' tuple dimensions [{}] require {} strings, above storage capacity {}. Use a smaller shape.",
                                                                               path().toString(), string_utilities::FormatDimensions(dims), totalTuples, capacity));
  }

  const auto* arrayPtr = mode == Mode::Preflight ? StringArray::CreateWithStore(dataStructure, name, std::make_shared<EmptyStringStore>(dims), std::nullopt, dataObjectId) :
                                                   StringArray::CreateWithValues(dataStructure, name, dims, std::vector<std::string>(totalTuples, m_InitializeValue), dataObjectId);
  if(arrayPtr == nullptr)
  {
    if(parentObjectPtr != nullptr && parentObjectPtr->getDataObjectType() == DataObject::Type::AttributeMatrix)
    {
      auto* attrMatrixPtr = dynamic_cast<AttributeMatrix*>(parentObjectPtr);
      std::string amShape = fmt::format("Attribute Matrix Tuple Dims: {}", fmt::join(attrMatrixPtr->getShape().requireDimensions(), " x "));
      std::string arrayShape = fmt::format("String Array Tuple Shape: {}", fmt::join(dims, " x "));
      return MakeErrorResult(-6003, fmt::format("{}Unable to create String Array '{}' inside Attribute matrix '{}'. Mismatch of tuple dimensions. The created String Array must have the same tuple "
                                                "dimensions or the same total number of tuples.\n{}\n{}",
                                                k_Prefix, name, parentPath.toString(), amShape, arrayShape));
    }

    return MakeErrorResult(-6004, fmt::format("{}CreateStringArrayAction: Unable to create StringArray at '{}'", k_Prefix, path().toString()));
  }
  return {};
}

IDataAction::UniquePointerType CreateStringArrayAction::clone() const
{
  return std::make_unique<CreateStringArrayAction>(m_Dims, getCreatedPath(), m_InitializeValue);
}

const TupleShapeType& CreateStringArrayAction::dims() const
{
  return m_Dims;
}

DataPath CreateStringArrayAction::path() const
{
  return getCreatedPath();
}

std::vector<DataPath> CreateStringArrayAction::getAllCreatedPaths() const
{
  return {getCreatedPath()};
}
} // namespace nx::core
