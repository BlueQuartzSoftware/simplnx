#pragma once

#include "simplnx/Common/TupleShapeType.hpp"

#include "simplnx/Filter/Output.hpp"
#include "simplnx/simplnx_export.hpp"

namespace nx::core
{
/**
 * @brief Creates a StringArray in a DataStructure.
 */
class SIMPLNX_EXPORT CreateStringArrayAction : public IDataCreationAction
{
public:
  CreateStringArrayAction() = delete;

  /**
   * @brief Constructs a CreateStringArrayAction.
   * @param tDims The tuple dimensions
   * @param path The path where the StringArray will be created
   * @param initializeValue The initial value for all strings
   */
  CreateStringArrayAction(TupleShapeType tDims, const DataPath& path, std::string initializeValue = "");

  ~CreateStringArrayAction() noexcept override;

  CreateStringArrayAction(const CreateStringArrayAction&) = delete;
  CreateStringArrayAction(CreateStringArrayAction&&) noexcept = delete;
  CreateStringArrayAction& operator=(const CreateStringArrayAction&) = delete;
  CreateStringArrayAction& operator=(CreateStringArrayAction&&) noexcept = delete;

  /**
   * @brief Creates the StringArray at the configured path.
   *
   * Preflight preserves the tuple shape in an EmptyStringStore. Reading or writing
   * a string in this placeholder throws. Execution initializes every tuple with
   * the supplied string.
   *
   * @param dataStructure Destination data structure.
   * @param mode Preflight or execute action mode.
   * @return An error if the parent is missing, the shape is invalid or insertion fails.
   * @warning On failure, the data structure may be inconsistent.
   *
   * Execution-dependent output starts with metadata only. The first resize of the owning
   * matrix or standalone array resolves its dimensions. Only execute mode allocates values.
   */
  Result<> apply(DataStructure& dataStructure, Mode mode) const override;

  /**
   * @brief Returns a copy of the action.
   * @return UniquePointer A unique pointer to the cloned action
   */
  UniquePointerType clone() const override;

  /**
   * @return The requested tuple shape.
   */
  const TupleShapeType& dims() const;

  /**
   * @return The path of the StringArray to create.
   */
  DataPath path() const;

  /**
   * @brief Returns all of the DataPaths to be created.
   * @return std::vector<DataPath>
   */
  std::vector<DataPath> getAllCreatedPaths() const override;

private:
  TupleShapeType m_Dims;
  std::string m_InitializeValue;
};
} // namespace nx::core
