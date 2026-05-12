#include "CreateStringArrayAction.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/BaseGroup.hpp"
#include "simplnx/DataStructure/EmptyStringStore.hpp"
#include "simplnx/DataStructure/StringArray.hpp"
#include "simplnx/Utilities/DataArrayUtilities.hpp"
#include "simplnx/Utilities/StringUtilities.hpp"

#include <fmt/core.h>

#include <numeric>
#include <utility>

using namespace nx::core;

namespace nx::core
{
CreateStringArrayAction::CreateStringArrayAction(const std::vector<usize>& tDims, const DataPath& path, std::string initializeValue)
: IDataCreationAction(path)
, m_Dims(tDims)
, m_InitializeValue(std::move(initializeValue))
{
}

CreateStringArrayAction::~CreateStringArrayAction() noexcept = default;

Result<> CreateStringArrayAction::apply(DataStructure& dataStructure, Mode mode) const
{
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

    dataObjectId = parentObjectPtr->getId();
  }

  if(m_Dims.empty())
  {
    return MakeErrorResult(-6002, fmt::format("{}CreateStringArrayAction: Tuple Shape was empty. Please set the number of tuples.", k_Prefix));
  }

  std::string name = path().getTargetName();

  const std::string shapeContext = fmt::format("String array '{}' tuple", path().toString());
  auto tupleCount = ComputeDimensionProduct(m_Dims, shapeContext, dimension_conversion::k_StringTupleOverflow);
  if(tupleCount.invalid())
  {
    return ConvertResult(std::move(tupleCount));
  }
  const usize totalTuples = tupleCount.value();
  const usize capacity = std::vector<std::string>().max_size();
  if(totalTuples > capacity)
  {
    return MakeErrorResult(dimension_conversion::k_StringCapacity, fmt::format("String array '{}' tuple dimensions [{}] require {} strings, above storage capacity {}. Use a smaller shape.",
                                                                               path().toString(), string_utilities::FormatDimensions(m_Dims), totalTuples, capacity));
  }

  // Distinguish failure modes BEFORE creating the array so the error message
  // tells the caller exactly what's wrong instead of always blaming dim mismatch.
  // Creation -> AttemptToAddObject -> parent->canInsert() returns false for
  // multiple distinct reasons (name collision, dim mismatch, cycle); the previous
  // implementation's catch-all "Mismatch of tuple dimensions" message reported
  // identical dims when the actual problem was a duplicate name.
  if(auto* parentGroupPtr = dynamic_cast<BaseGroup*>(parentObjectPtr); parentGroupPtr != nullptr)
  {
    if(parentGroupPtr->contains(name))
    {
      return MakeErrorResult(-6005, fmt::format("{}A DataObject named '{}' already exists inside '{}'. Either remove the existing object first or use a different name. "
                                                "(If you are running a multi-filter pipeline where an upstream filter already created this array, the downstream filter "
                                                "should reuse it via a selection parameter rather than re-creating it.)",
                                                k_Prefix, name, parentPath.toString()));
    }
  }

  if(auto* attrMatrixPtr = dynamic_cast<AttributeMatrix*>(parentObjectPtr); attrMatrixPtr != nullptr)
  {
    const auto& amShape = attrMatrixPtr->getShape();
    const usize amTotalTuples = std::accumulate(amShape.cbegin(), amShape.cend(), static_cast<usize>(1), std::multiplies<>());
    if(amTotalTuples != totalTuples)
    {
      return MakeErrorResult(-6003, fmt::format("{}Unable to create String Array '{}' inside Attribute matrix '{}'. Mismatch of tuple dimensions. The created String Array must have the same tuple "
                                                "dimensions or the same total number of tuples.\nAttribute Matrix Tuple Dims: {}\nString Array Tuple Shape: {}",
                                                k_Prefix, name, parentPath.toString(), fmt::join(amShape, " x "), fmt::join(m_Dims, " x ")));
    }
  }

  const auto* arrayPtr = mode == Mode::Preflight ? StringArray::CreateWithStore(dataStructure, name, std::make_shared<EmptyStringStore>(m_Dims), std::nullopt, dataObjectId) :
                                                   StringArray::CreateWithValues(dataStructure, name, m_Dims, std::vector<std::string>(totalTuples, m_InitializeValue), dataObjectId);
  if(arrayPtr == nullptr)
  {
    // The pre-checks above should have caught the common failure modes; if we
    // get here it's an unexpected condition (e.g. cycle detection or a parent
    // group type that does not accept arrays).
    return MakeErrorResult(-6004,
                           fmt::format("{}Unable to create StringArray at '{}'. The parent '{}' rejected the new object for an unexpected reason.", k_Prefix, path().toString(), parentPath.toString()));
  }
  return {};
}

IDataAction::UniquePointerType CreateStringArrayAction::clone() const
{
  return std::make_unique<CreateStringArrayAction>(m_Dims, getCreatedPath(), m_InitializeValue);
}

const std::vector<usize>& CreateStringArrayAction::dims() const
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
